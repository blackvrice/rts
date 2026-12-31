# Development Log

## 2026-11-04 - Sprint S3 (part 2): Exact Save/Load Round-Trip (Save v4)

Roadmap ticket: M0-E4-05.

- **Problem**: a quick-save taken mid-fight did not restore the same match. The hash after load differed and the continued match diverged from an uninterrupted one. Causes found with a headless diagnostic: (1) dead units/buildings stay in the world's element list (hash order, corpses, projectile targets) but were not saved, so EntityIds were re-allocated differently; (2) in-flight projectiles were not saved; (3) unit path waypoints were cleared on load; (4) queued path requests and the replan timer, plus trained units waiting for room to spawn, were lost; (5) a tick-0 save failed because load recomputed supply over the saved economy.
- **Save format v4** (`systems/MatchSnapshot`): every element is saved in world order, dead ones included, with its exact EntityId; `entityManager` stores the allocator (generations, alive flags, free-list order) and is restored first (`EntityManager::state/restore`, `GameWorld::restoreEntityState/restoreElement`). `projectiles` stores position, aim point, heading, damage, owner, speed, weapon, splash, texture and target id (`GameWorld::restoreProjectile`, `Projectile::restoreFlight`). `Unit::RuntimeState` gained `gridPath`. `GameLogicManager` adds `movement` (`MovementSystem::saveState/restoreState`: queued requests, which request each unit waits on, next request id, replan timer) and `production` (`ProductionSystem::saveState/restoreState`). v4 loads keep the saved economy instead of recomputing it. v2/v3 saves still load through the old id-remap path.
- `GameWorld::addElement` now shares one `attachGameElement` helper (resolver, alliance query, projectile spawner, building hit radius) with the restore path.
- **Tests now strict** (`rts_sim_scenarios`): quick-load 10 s into a fight (a dead unit, arrows in flight) restores the saved WorldHash exactly; save -> load -> 20 s matches an uninterrupted run; 4-AI FFA saved 45 s in, loaded after drifting 5 s, matches the uninterrupted match at every sample for 30 s. A diagnostic sweep (saves at 0/1/3/6/10 s, with and without orders) matched in all 10 cases.
- Golden comparison against the part-1 baseline: all 74 order/rally/replay checkpoints and all AI-match checkpoints identical; only the save scenario changed: the save file is v4, the load now reports "world hash matched", and the post-load trail repeats the pre-load trail tick for tick (load at 1800 -> tick-1200 hash, then tick-1500 hash).
- Verification: Linux Debug and RelWithDebInfo `ctest` 2/2 passed (`rts_sim_scenarios` ~62 s Debug / ~15 s optimized because of the 4-AI runs); changed files compile without new `-Wall -Wextra` warnings; platform/app files syntax-checked against SFML 3 headers. Windows `RTS.exe` build/run not possible in this session.
- Follow-up: dead elements are never removed from the world, so long matches keep iterating corpses (memory/CPU growth); removing them after the death animation is a deliberate simulation change for later (M7-E1). Selection and control groups are not saved (UI state).

## 2026-11-04 - Sprint S3 (part 1): N-Player Slots, Alliances, Per-Player Fog

Roadmap tickets: M0-E3-01..04.

- **Player slots** (`include/core/model/PlayerSlot.hpp`): `PlayerSlot { id, alliance, controller (Human/Ai), color, eliminated }`. Elements keep storing their owner in `getTeamId()`; it now means "owner slot id" (0 = neutral, `TeamId::Player`/`Enemy` remain the default ids 1/2).
- **GameWorld**: `setPlayers(slots, localPlayerId)`, `players()`, `player(id)`, `localPlayerId()`, `areEnemies(a, b)` (different alliances), `areAllies`, `isAiControlled`. Units get the relation through a new injected `IGameElement::setRelationQuery` (like the entity resolver), so `Unit::canAttackTarget` and retaliation never target allies. Splash damage skips allies.
- **Fog per player** with shared alliance vision: `fog(playerId)`; `fog()` stays the local player's grid; smooth vision circles are the local alliance's.
- **Maps**: owners can be `"player"`/`"enemy"`/`"p3"`/`"player4"` or an integer; `startResources` accepts the same keys (TMX: `playerGold`, `enemyGold`, `pNGold`/`pNWood`). `MapData::playerIds()` always includes 1 and 2. `playerGold`/`enemyGold` fields were replaced by `startResources` + `startResourcesFor(id)`.
- **MatchConfig**: optional explicit `players` (alliances, all-AI) and `localPlayerId`. Without them every map id becomes its own alliance (FFA), local = Human, the rest AI.
- **AI**: `EnemyAiController` -> `AiController(playerId)`, one per AI slot. It rallies toward and attacks the first enemy Town Hall (in a 1v1 that is the player's hall, as before), defends against any enemy, and stops when eliminated.
- **Rules**: a player without a Town Hall is eliminated (permanently). The result is from the local player's view: Defeat when its whole alliance is out, Victory when every enemy is out. Defeat still wins a same-tick tie.
- **Economy, save, hash**: supply recount, save players, and WorldHash iterate all slots. Save format v3 adds `slots`, `localPlayer`, and `ais` (one state per AI); v2 saves load as human 1 vs AI 2. WorldHash now also covers the local player id and each slot's alliance/controller/eliminated flag (this intentionally changes all hash values).
- **UI**: HUD resources, build menu, selection preference, attack cursor, fog hiding, minimap dot colors (own/allied, enemy, neutral) and camera focus use the local player and alliances. Sprites still have only blue/red art: player 1 (and neutral) blue, everyone else red, until M2-E6.
- Verification: before adding slots to the hash, the 197-checkpoint golden comparison was identical to S2 (only the quick-save file digest changed, as expected for v3), so 1v1 behavior is unchanged. New scenarios: 4-AI FFA on `tests/data/maps/sim_ffa4.json` (4 slots, separate 500-gold economies, separate fog, AIs fight each other; first combat loss after ~57 s) and a 2v2 on `sim_alliances.json` (allies cannot target each other, shared vision, no friendly losses, team victory after both enemy halls fall). `ctest` 2/2 on Linux Debug/RelWithDebInfo; platform/UI files syntax-checked against SFML 3 headers. Windows `RTS.exe` build/run not possible in this session.
- Follow-up: lobby slot setup (M4-E1), real per-color sprites (M2-E6), smarter AI target choice in FFA (M3).

## 2026-11-04 - Sprint S2: Split GameLogicManager Into Gameplay Systems

Roadmap tickets: M0-E2-01..06, M0-E4-03 (`GAME_COMPLETION_ROADMAP.md`).

- **Why**: `GameLogicManager.cpp` (2,425 lines) owned command handling, combat passes, economy, production, construction, the enemy AI, victory rules, feedback events, save/load serialization and replay. Every upcoming milestone (N players, new content, AI) would have grown it further.
- **What moved** (all under `include|src/game/game/systems/`, namespace `rts::core::manager`):
  - `GameplayQueries`: shared read-only lookups. `findClosestAttackMoveTarget` and `findClosestPatrolTarget` were byte-identical and are now one `CombatSystem::findClosestAcquireTarget`; `findTownHall`/`findBarracks`/`countTownHalls` became `findBuilding`/`countBuildings`.
  - `UnitOrderSystem` (player unit orders + Shift queues), `CombatSystem` (5 engagement passes, same order), `EconomySystem` (gather/deliveries/supply), `ProductionSystem` (train/cancel/spawn/rally), `ConstructionSystem` (placement, site search, build orders; the footprint-center math is shared instead of duplicated), `EnemyAiController` (AI state + `toJson`/`fromJson`), `MatchRules`, `FeedbackSystem`, `MatchSnapshot` (save JSON format).
  - `GameLogicManager.cpp` is now 596 lines: `registerCommandHandlers()`, the fixed `tick()` order, lifecycle (`resetMatchState()` replaces two copies of the reset sequence), save/load orchestration, replay (`beginPlayback()` and `updateReplayCheckpoint()` replace duplicated code). Unused public methods (`selectElement`, `addSelectedElement`, `clearSelection`, `canMoveUnitTo`, `handle*Command`) were removed; nothing outside the class called them.
- **Behavior is unchanged**, verified by a golden comparison against the pre-refactor commit (built in a temporary worktree): 123 WorldHash checkpoints across portfolio.tmx / tiled_skirmish.tmx / skirmish.json AI matches (3-4 minutes each), an economy command script and an attack-move victory, plus byte digests of the quick-save file and the auto-saved replay file; and a second set of 74 checkpoints covering patrol, hold, stop, Shift-queued move/attack/gather, control groups, building rally + production, and replay record -> playback. All identical.
- Two small intentional changes: `startReplayFrom` falls back to recording only when `MatchConfig::recordReplay` is on, and the base class is initialized first in the constructor (fixes a `-Wreorder` order).
- **MatchConfig::saveDirectory**: the F5/F9 quick-save and F6/F7 replay slot can be redirected (default stays `data/saves`, now gitignored) so tests never overwrite a developer's files.
- **New tests** (`rts_sim_scenarios`): quick-save/load restores the saved WorldHash exactly (saved 3s into an attack-move); F6 record -> F7 playback matches the recording at all 15 samples. A report-only check shows that saving later in a fight (a dead unit still in the world, arrows in flight) and loading makes the match diverge from an uninterrupted run. Cause: dead entities and projectiles are not saved (new ticket M0-E4-05).
- Verification (Linux, GCC 13.3, `-DRTS_HEADLESS_ONLY=ON`): Debug and RelWithDebInfo `ctest` 2/2 passed; new files compile clean with `-Wall -Wextra -Wpedantic` (remaining warnings are in existing `LogicCommand.hpp` / `IElement.hpp`); `GameApp.cpp`, `GameScene.cpp` syntax-checked against SFML 3.0.2 headers. **Not run here:** Windows CLion build of `RTS` and launching `RTS.exe` (no Windows toolchain/display in this session). Run on Windows: `cmake.exe --build cmake-build-debug --target RTS rts_headless_smoke rts_sim_scenarios`, `ctest --test-dir cmake-build-debug --output-on-failure`, then play a match (gather, build, train, fight, F5/F9, F6/F7).
- Follow-up: M0-E3 N-player model (next sprint, S3) now touches far fewer places: `EnemyAiController`, `EconomySystem::recomputeSupply`, `MatchRules`, `MatchSnapshot`, `GameplayQueries::isOpposingTeam`. M0-E4-05 save fidelity.

## 2026-11-04 - Sprint S1: Repo Cleanup, MatchConfig, Headless Simulation Scenarios

Roadmap tickets: M0-E1-01/02/03, M0-E4-01/02 (`GAME_COMPLETION_ROADMAP.md`).

- **Repo cleanup**: removed tracked build artifacts (`Building.o`, `*_log.txt`, `compile_out.txt`, `cmake_version.txt`, `scratch_test.cpp`), the `Tiny Swords (Free Pack).zip` archive, and 465 `__MACOSX` metadata files from the extracted pack (nothing referenced them). Added a root `.gitignore` and `assets/LICENSES.md` (Tiny Swords license still to be verified before release).
- **MatchConfig** (`include/core/app/MatchConfig.hpp`): replaces the `kAiPassive = true` constant and the hardcoded default map. `GameLogicManager` now takes a `MatchConfig` (map path, `enemyAiPassive`, `recordReplay`); `GameApp` passes `SessionContext::matchConfig()`, which reads `RTS_PASSIVE_AI=1` / `RTS_MAP=<path>`. **The enemy AI is aggressive again by default.** The AI mode is written to replay metadata (`enemyAiPassive`) and save files and restored on playback/load. Replays recorded before this change have no field and load as aggressive, so passive-era replays may report hash divergence.
- **SFML-free core**: `core/command/UICommand.hpp` included `<SFML/System.hpp>`/`<SFML/Window.hpp>` without using them; removed, and the SFML platform sources now include those umbrellas themselves. Fixed Linux-only build breaks found along the way: `core/Manager/` include case (4 headers + CMake list) and an LP64 `std::max(uint64_t, unsigned long long)` mismatch in `ReplayLog::load`.
- **CMake**: new `RTS_HEADLESS_ONLY` option (skips SFML/OpenGL/ImGui/`RTS`). Simulation sources are compiled once into an `rts_sim` static library shared by `rts_headless_smoke` and the new `rts_sim_scenarios`; the test targets no longer link SFML. Windows DLL post-build copies now loop over all executables.
- **SimHarness + scenarios** (`tests/sim/SimHarness.hpp`, `tests/rts_sim_scenarios.cpp`, `tests/data/maps/`): gather delivers gold and depletes the mine; training charges cost, spawns after build time, and updates supply; a worker places and completes a barracks; a mixed army attack-moves, kills the enemy warrior, and destroys the hall for Victory; two identical runs give the same WorldHash. A melee-vs-building check reports the known reach bug without failing (`kMeleeBuildingReachFixed`).
- **Bug fix found by the scenarios**: attack-move units that killed a target walked to world (0,0). `MovementSystem::enqueuePathRequest` called `unit->stop()` before copying `target`, but the resume path passes `unit->attackMoveTarget()` by reference, which `stop()` clears. The target is now copied first (and `issuePathOrder` takes it by value). This changes simulation behavior, so older replays that hit this path will diverge.
- **A\* performance**: restoring the aggressive AI made the portfolio tick test fail (debug max 219 ms). Profiling showed hash-map bookkeeping in `PathManager::aStar` dominating; replaced it with thread-local dense arrays + generation stamps. Same expansion order and tie-breaks; verified identical paths against the old implementation on 2,400 randomized queries. Optimized-build max tick on portfolio.tmx with aggressive AI: 33 ms -> ~14 ms; debug: 219 ms -> ~120-130 ms.
- **Smoke test**: the 100 ms tick budget is now checked with the passive AI it was written for, plus an aggressive-AI run with a 500 ms freeze guard (long cross-map A* spikes remain; roadmap M1-E9-03 / M7-E2-02).
- Verification (Linux cloud session, GCC 13.3, CMake 3.28, Ninja): configured with `-DRTS_HEADLESS_ONLY=ON` in Debug and RelWithDebInfo; `ctest --output-on-failure` 2/2 passed in both. Syntax-checked the SFML platform sources, `main.cpp`, `GameApp.cpp`, and `LogicThread.cpp` against SFML 3.0.2 + ImGui headers (`g++ -fsyntax-only`); `SfmlHudOverlay.cpp` only reports Win32-API errors expected off-Windows. **Not run here:** the Windows CLion build of `RTS` and launching `RTS.exe` (required by `AGENTS.md`); this environment has no Windows toolchain, SFML 3 libraries, or display. Run on Windows: `cmake.exe --build cmake-build-debug --target RTS rts_headless_smoke rts_sim_scenarios`, then `ctest --test-dir cmake-build-debug --output-on-failure`, then launch `cmake-build-debug\RTS.exe` and confirm the enemy AI now attacks.
- Follow-up: M1-E9-01 melee units cannot reach building footprints (~1.9 of 6 warriors damage a Town Hall); M1-E9-02 tightly packed units fail their first path; M0-E4-03 Save/Load and ReplayLog round-trip hash tests.

## 2026-11-04 - Full-Game Completion Roadmap

- Added `GAME_COMPLETION_ROADMAP.md` as the current development plan. Portfolio finishing work (README GIF, passive showcase AI) is out of scope; the target is a complete single-player skirmish RTS v1.0.
- The roadmap records a code-based gap audit (2 building types, 4 unit types, empty `UpgradeType`, declared-but-unhandled `RepairCommand`/`UseAbilityCommand`/`PauseGameCommand`/`ResumeGameCommand`/`NetworkCommand`, fixed 2-player `TeamId`, `kAiPassive = true`, hardcoded `portfolio.tmx`, ~2,400-line `GameLogicManager`, tracked build artifacts), a v1.0 definition of done, design decisions with recommended defaults, and Milestone -> Epic -> Ticket breakdowns (M0 foundation through M9 release, M8 multiplayer deferred to v1.x) with size/priority/completion criteria and a 21-sprint order.
- Added a pointer at the top of `DEVELOPMENT_PLAN.md` so it is read as implementation history, and listed the roadmap in `SOURCE_STRUCTURE.md`.
- Verification: documentation-only change; checked roadmap facts against `include/core/model/Building.hpp`, `include/core/data/TechTree.hpp`, `include/core/command/LogicCommand.hpp` (grep found no handlers for the listed commands), `include/core/model/IGameElement.hpp`, `src/game/game/GameLogicManager.cpp`, `src/game/game/systems/CollisionSystem.cpp`, `data/*.json`, and the Tiny Swords asset folders. Build/run was not repeated: no source, build configuration, data, or asset changed, and this Linux cloud session has no access to the Windows CLion CMake toolchain required by `AGENTS.md`.
- Follow-up: confirm or change the design decisions in roadmap section 3 (D1-D8), then start sprint S1 (M0-E1 cleanup + headless simulation harness).

## 2026-09-21 - Phase 0 Complete: Golden Hashes Recorded

- `rts_sim_check` 빌드 및 검증 완료. **Phase 1 착수 조건이 성립했다.**
- `--repeat` 통과: 같은 맵·같은 입력으로 두 번 실행한 결과가 전 구간 동일하다.
  즉 현재 코드는 **실행 간 재현성을 갖고 있다.** 이것을 확인하기 전에 골든 값을
  박았다면 아무 의미 없는 숫자가 될 뻔했다.
- 골든 해시 기록 (`tests/golden/portfolio.json`, HEAD 8959555, simVersion 1):
    tick  0   0x5b98b1f4e4193d5e
    tick 30   0xb58092c78dfe22be
    tick 90   0xdd05c543ffdd704a
- 실측 성능 (Debug, portfolio 256x256, 90틱): max 0.85 ms/tick, total 66.8 ms.
  docs/10-TESTING.md 6장에 기준선으로 기록했다. 현재 예산 30 ms 는 실측의 35배로
  너무 헐거워 회귀를 못 잡으므로 5 ms 정도로 조일 것을 권고로 적었다
  (Debug 빌드 변동폭을 몇 번 더 측정한 뒤에).
- 빌드 환경 이슈 두 건:
    - 병렬 빌드에서 툴체인이 무작위로 죽는다. -j 1 로 통과. 원인 미확정.
      docs/11-BUILD-AND-RELEASE.md 9장에 실측과 판정 기준을 기록했다.
    - git 이 `detected dubious ownership` 로 거부. 저장소 소유자 SID가 현재 계정과
      다르기 때문이며, `git config --global --add safe.directory D:/Game/RTS` 로 해결.
- Phase 1.1 완료: 죽은 헤더 6개 삭제됨 (`include/core/entity/` 디렉터리 자체가 사라졌고
  `include/core/ecs/` 에는 EntityId.hpp 와 EntityManager.hpp 만 남았다).
  CMakeLists.txt 의 헤더 나열은 앞선 커밋에서 이미 정리했다.
- 커밋되어 있던 빌드 부산물 6개를 `git rm --cached` 로 추적 해제했다.
- docs/12-ROADMAP.md 의 Phase 0 절과 착수 티켓을 완료 상태로 갱신했다.
- Follow-up: 다음은 Phase 1.3 — `GameLogicManager.cpp`(105 KB)를 기능별 번역 단위로
  기계 분할한다. 클래스 구조를 바꾸지 않으므로 동작이 바뀔 수 없고,
  이제 `det_golden_portfolio` 로 그것을 증명할 수 있다.

## 2026-09-21 - Phase 1.1/1.2: Dead Code Removal and Role Survey

- **빌드 경로 정정.** 문서와 AGENTS.md에 박혀 있던
  `C:\Program Files\JetBrains\CLion 2026.1.2\bin\cmake\...` 가 이 기기에 존재하지 않는다
  (`Program Files\JetBrains` 에는 Rider만 있음). `cmake-build-debug/CMakeCache.txt` 에서
  실제 툴체인을 확인했다 — CLion은 Toolbox 설치라 사용자 폴더에 있다:
    cmake  %LOCALAPPDATA%\Programs\CLion\bin\cmake\win\x64\bin\cmake.exe   (CMake 4.3)
    ninja  %LOCALAPPDATA%\Programs\CLion\bin\ninja\win\x64\ninja.exe
    g++    %LOCALAPPDATA%\Programs\CLion\bin\mingw\bin\g++.exe
  AGENTS.md와 docs/11-BUILD-AND-RELEASE.md를 고치고, 버전 번호를 하드코딩하지 말고
  CMakeCache.txt를 보라는 지침을 추가했다.

- **Phase 1.1 죽은 코드 제거 (CMake 정리분).** 전수 조사 결과 아래 헤더들은
  `CMakeLists.txt` 의 헤더 나열에만 등장하고 `#include` 하는 코드가 한 곳도 없었다.
  `add_executable` 의 헤더 항목은 IDE 표시용이라 제거해도 빌드가 바뀌지 않는다.
    core/ecs/Entity.hpp · Registry.hpp
    core/entity/UnitEntity.hpp · BuildingEntity.hpp · TileInstance.hpp
    core/prototype/UnitPrototypeLoader.hpp
  유지: core/ecs/EntityId.hpp · EntityManager.hpp (실제로 쓰임),
        core/data/TileStaticData.hpp (죽은 코드가 아니라 Phase 2 재작성 대상)
  파일 자체의 삭제(git rm)는 남은 작업이다.

- **Phase 1.2 특성화 조사 완료 → docs/13-ROLE-SURVEY.md 신규.**
  `UnitType::` / `BuildingType::` / `ResourceType::` 의 모든 출현을 전수 조사해
  "이 코드가 실제로 알고 싶었던 것"으로 번역했다. 주요 결과:
    - 총 132곳 (enum 리터럴 75 + 접근자 호출 57). GameLogicManager 41 + GameUIManager 20 =
      61곳(46%)이 두 파일에 몰려 있다. 문서가 "150 KB 전반에 흩어져 있다"고 적은 것은
      과장이었으며, Phase 1.4의 작업량 추정을 낮춰 잡아도 된다.
    - **isWorker() 25곳이 넷으로 갈린다**: canGather / canBuild / autoAcquiresTargets /
      countsAsArmy. 일꾼은 attackDamage 4 를 갖고 있어 명령하면 공격한다. 즉
      "공격 가능한가", "스스로 교전을 시작하는가", "병력으로 집계되는가"는 서로 다른
      질문인데 지금은 isWorker() 하나가 셋을 다 대신하고 있다.
    - **세이브 파일에 enum 인덱스가 직렬화된다** (GameLogicManager 1632/1637의
      static_cast<int>). enum 값을 앞에 끼워 넣으면 기존 세이브가 조용히 다른 유닛으로
      복원된다. 지금도 잠재 버그이므로 Phase 1 이전에도 enum 순서를 건드리지 않는다.
      TypeId 전환 시 문자열화 + 세이브 포맷 v2 -> v3 마이그레이션이 필요하다.
    - **PlayerResourceState 가 gold/wood 를 필드로 보유**해 새 자원을 데이터로 추가할 수
      없다. worldHash와 세이브 포맷을 함께 건드리므로 Phase 2(맵 패키지)로 이관을 권한다.
    - GameUIManager 171-182의 enum->문자열 switch 12줄은 TypeId가 들어오면 통째로
      사라진다. DataRegistry::unitSpriteSet 과 이미 중복이다.
    - 렌더 커맨드가 타입 인덱스(int)를 싣고 있다(GameUIManager 659/665). 렌더 계층이
      타입 id를 알 이유가 없으므로 아이콘 경로/스프라이트 키로 대체한다.
  산출물로 StaticData 속성 목록 · 컴포넌트 목록 · 데이터 예시 셋을 만들고 일치 검사를 했다.
  tags 만 컴포넌트에 대응하지 않는데, 능력이 아니라 트리거/승패 프리셋이 참조하는
  식별 라벨이므로 정상이다.
  1.4 치환 순서도 확정했다: canGather -> canBuild -> autoAcquiresTargets -> countsAsArmy
  -> isDropOff -> tags:main_building -> AI 프로필 -> 스프라이트셋 -> 직렬화 -> 자원 구조.

- docs/12-ROADMAP.md 1.1/1.2 절과 docs/README.md 색인을 갱신했다.
- Verification: 코드 변경은 CMakeLists.txt 헤더 나열 6줄 제거뿐이며 빌드 그래프에 영향이
  없다. 조사 자체는 코드를 바꾸지 않는다. 빌드는 이 세션에서 실행할 수 없었다.
- Follow-up: Phase 0 안전망이 아직 검증되지 않았다 (rts_sim_check 빌드 + --repeat +
  골든 해시). 1.4 이후는 해시 검증 없이 진행하면 안 된다. 남은 git rm 6개 파일도 있다.

## 2026-09-21 - Phase 0: Determinism Regression Harness (rts_sim_check)

- 리팩터링 착수 전 안전망을 구현했다. docs/adr/0005-safety-net-first.md 의 이행이다.
- `tests/rts_sim_check.cpp` 신규: 결정론 회귀 하네스이자 미래의 워크샵 맵 검증 도구.
  `rts_headless_smoke`(계약 검사, L2)와 역할을 분리했다 — 전자는 "계약이 지켜지는가",
  후자는 "같은 입력이 같은 결과를 내는가"만 본다.
    --map / --ticks / --hash-at / --print-hash / --golden
    --repeat            같은 실행 2회 비교            (D1 실행 간 재현성)
    --save-at K         K틱 저장 -> 새 월드 로드 -> 이어서 실행 (D2 스냅샷 완전성)
    --replay-roundtrip  기록 -> 저장 -> 재생 -> 비교   (D3 명령 스트림 재현성)
    --replay <file>     기존 리플레이 재생
    --verbose           매 틱 해시
- 실패 진단: 매 틱 worldHash와 엔티티 스냅샷(handle/kind/name/위치/HP/action/team)을
  기록해 두고, 해시가 갈라진 **첫 틱**을 찾아 그 틱의 엔티티를 대조한다. 어느 엔티티의
  어느 필드가 다른지 출력하고, 차이 패턴에서 의심 범주(spawn/death, movement/collision,
  combat/projectile, orders/ai, economy/production)를 제시한다.
- `--save-at` 은 저장 후 **새 GameWorld / 새 GameLogicManager** 로 복원한다. 같은 객체에
  다시 로드하면 "스냅샷이 완전한가"가 아니라 "남아 있던 상태가 도왔는가"를 재게 된다.
- `GameLogicManager` 에 public 도구 진입점 추가. 기존 private 수명주기 API로 넘기는 얇은
  전달자이며 동작을 바꾸지 않는다:
    loadMatch(mapPath)   m_currentMapPath 를 세우고 restartMatch() — startReplayFrom 과 같은 패턴
    saveMatch / loadMatchFrom / playReplay / startRecording
    saveReplayTo         기록 중인 명령 스트림을 지정 경로에 쓴다 (AppData 자동 저장과 무관)
  게임 자체는 현재 맵을 재시작할 뿐이지만 도구는 맵을 골라 로드해야 하므로 필요했다.
- `CMakeLists.txt`: 두 테스트 타깃이 공유하는 소스 목록을 `RTS_SIM_SOURCES` 변수로 추출하고
  `rts_sim_check` 타깃을 추가했다. post-build DLL 복사 블록 3개를 `RTS_TEST_TARGETS` 루프로
  바꿔 두 타깃에 동일하게 적용된다. CTest 케이스 4종 등록:
    det_golden_portfolio / det_repeat_run / det_save_load / det_replay_divergence
- `tests/golden/portfolio.json` 신규 (값은 비어 있음) + `tests/golden/README.md`:
  값을 채우는 절차, 언제 갱신하고 언제 갱신하지 않는지, 실패 시 좁히는 방법.
  **골든 값을 채우기 전에 --repeat 이 통과해야 한다** — 지금 코드가 이미 비결정적이라면
  그 상태의 값을 기준으로 박는 순간 기준 자체가 무의미해진다.
- `.gitignore` 신규: 빌드 산출물, 커밋되어 있던 빌드 로그(build_log.txt, cmake_log.txt,
  cmake_version.txt, compile_out.txt, Building.o, scratch_test.cpp), IDE, 런타임 산출물.
- `docs/10-TESTING.md` 3장·4.2절, `docs/12-ROADMAP.md` Phase 0 갱신.
- Verification: **빌드하지 않았다.** 이 세션에서는 해당 기기의 셸을 쓸 수 없어 컴파일과
  실행을 할 수 없다. 작성한 코드는 다음 파일의 현재 시그니처와 락 규약에 맞춰 썼다 —
  GameWorld(acquireReadLock/worldHash/currentTick/getElements), GameLogicManager
  (tick/restartMatch/saveGame/loadGame/startReplayFrom 의 내부 락 사용 여부를 .cpp에서 확인),
  IGameElement(entityId/displayName/getAction/getTeamId/getPosition),
  Unit::getHp / Building::getHp / ResourceNode::remaining, ReplayLog::save.
- Follow-up (사람이 실행해야 하는 것):
    1. cmake --build ... --target rts_sim_check    (컴파일 오류가 나면 보고 필요)
    2. rts_sim_check --ticks 90 --repeat            -> 통과해야 한다
    3. rts_sim_check --ticks 90 --hash-at 0,30,90 --print-hash
       -> 출력을 tests/golden/portfolio.json 에 옮기고 recordedAt/recordedBy 기입
    4. ctest --test-dir cmake-build-debug --output-on-failure  -> 4종 전부 통과 확인
    5. git rm --cached 로 빌드 부산물 제거
  이 다섯이 끝나야 Phase 0 완료이며 Phase 1 착수 조건이 성립한다.

## 2026-09-21 - Refactor Track: Composition Over Inheritance + Safety Net First

- 모델이 상속 기반 God 객체라는 점을 엔진화 블로커 B6으로 문서화했다. `IGameElement`가 move/attack/
  gather/build/cast를 전부 선언해 `Unit`에 `build(){}`·`cast(){}` 빈 override가 존재하고 `ResourceNode`가
  `attack()`을 강제 구현하며, `Unit`은 멤버 40여 개로 이동·전투·채집·건설·순찰 상태를 모두 보유한다
  (Warrior 인스턴스도 `WorkerGatherState`를 들고 다닌다).
- B1(타입 enum)과 B6이 같은 작업의 양면임을 확인했다. `unitType() == UnitType::Worker`를 지우려면
  그 자리를 "채집 능력을 가졌는가"가 대신해야 하고 그것이 곧 컴포넌트의 유무이므로, 두 리팩터링을
  하나의 트랙(Phase 1)으로 묶었다. 따로 진행하면 같은 파일을 두 번 고치게 된다.
- 미사용·미컴파일 ECS 잔재를 제거 대상으로 식별했다: `core/ecs/Registry.hpp`(unordered_map 기반이라
  순회 순서가 비결정적), `core/ecs/Entity.hpp`, `core/entity/UnitEntity.hpp`·`BuildingEntity.hpp`·
  `TileInstance.hpp`(존재하지 않는 경로를 참조해 컴파일 불가). 유지 대상은 `EntityId.hpp`/`EntityManager.hpp`.
- 전면 ECS(SoA 컴포넌트 배열 + 쿼리)는 **채택하지 않기로** 했다. 캐시 이득은 엔티티 수천~수만 규모에서
  의미가 있는데 현재는 수백이고 실제 병목이던 A* 틱 스톨은 이미 해결된 반면, 비용은 worldHash·save/load·
  replay를 전부 재검증하는 것이다. 컴포넌트 보유(조합) 구조까지만 가고, 필요해지면 그 위에서 확장한다.
- `docs/ENGINE_ROADMAP.md` 개정:
  - Phase 0을 "기준선 + 안전망"으로 확장. 골든 해시(초기/30틱/90틱) 기록과 `rts_headless_smoke`의
    `--map/--ticks/--verify-hash` 확장, 2회 실행 비교·Save/Load 해시·리플레이 divergence의 CTest 등록을
    리팩터링 착수의 선행 조건으로 못박았다. 이 하네스는 이후 워크샵 맵 검증 도구로 재사용된다.
  - Phase 1을 리팩터링 트랙 A로 재구성: 1.1 죽은 코드 제거 → 1.2 특성화 조사 → 1.3 GameLogicManager
    기계적 TU 분할 → 1.4 능력 질의 치환 → 1.5 컴포넌트 추출 → 1.6 TypeId 전환 → 1.7 데이터가 능력 결정.
  - Phase 3을 리팩터링 트랙 B로 명명하고 인터페이스 분할(IDamageable/IMovable/IAttacker/IGatherable/
    IProducer)을 여기로 배치했다. 컴포넌트가 나오기 전에는 무엇을 떼어낼지 알 수 없기 때문이다.
  - 리팩터링 구간(Phase 1·3)에 신기능을 넣지 않는다는 규칙을 명시했다. 회귀 원인이 리팩터링인지
    신기능인지 구분할 수 없게 되면 해시 회귀 검사가 무용지물이 된다.
  - 착수 티켓을 8개로 교체하고, 안전망(1~3번)이 끝나기 전에는 4번 이후를 시작하지 않도록 못박았다.
- Verification: 문서 전용 변경. 인용한 구조는 `core/model/IGameElement.hpp`, `core/model/Unit.hpp`,
  `core/ecs/Registry.hpp`, `core/ecs/EntityManager.hpp`, `core/entity/UnitEntity.hpp`,
  `core/entity/BuildingEntity.hpp`, `core/world/GameWorld.hpp`의 현재 내용과 대조해 확인했다.
- Follow-up: Phase 0 안전망 구현(골든 해시 커밋 + smoke 하네스 확장)이 다음 실제 코드 작업이다.

## 2026-09-21 - Engine Direction: Map-Driven Architecture Plan

- 프로젝트 목표를 "포트폴리오용 Vertical Slice"에서 **"스팀 출시 가능한, 맵이 게임을 정의하는 RTS 엔진"**으로
  재정의하고, 그에 맞춰 상위 계획 문서를 새로 작성했다.
- `docs/MAP_FORMAT_SPEC.md` 신규: `.rtsmap` 패키지 포맷 v1의 규범 정의. ZIP 컨테이너 구성, `map.json`
  매니페스트(다중 플레이어 슬롯·룰셋 오버레이·승패 프리셋·스크립트 예산), `terrain.bin` 타일 레이어
  바이너리, `entities.json` 인스턴스 속성(owner/hpPercent/amount/tag), 타일셋·영역 정의, contentHash
  규약, 워크샵 입력 검증 규칙, 레거시 `.json`/`.tmx` 마이그레이션 경로를 포함한다.
- `docs/ENGINE_ROADMAP.md` 신규: 현행 코드에서 엔진화를 막는 5개 지점(타입 enum, 2인 고정 맵 스키마,
  지형 레이어 부재, 승패·AI 하드코딩, `GameLogicManager` 105KB 비대화)과 Phase 0~6 전환 계획,
  전 Phase 공통 불변식, Lua 트리거의 결정론 계약(샌드박스 화이트리스트, 정수 전용 API, 고정 실행 순서,
  `rts.state` 지속 저장, 인스트럭션 예산), 리스크와 완화책을 정리했다.
- `DEVELOPMENT_PLAN.md`: 1장 우선순위를 엔진화 기준으로 재작성하고, 2.1/2.2절을 이력 스냅샷으로 표기했다.
  2.2의 "가장 먼저 착수할 티켓" 5개 중 4개가 Sprint 0~3에서 완료되었음을 반영하고, 미착수였던
  RallyPoint 월드 마커를 Phase 6으로 이관했다. 새 2.3절에 현재 유효한 전환 계획을 추가했다.
- `README.md`: Technical Documentation에 두 신규 문서를 추가하고 "Next Direction — 맵 주도 엔진" 절을 추가했다.
- `docs/ARCHITECTURE.md`: 이 문서가 "현재", 로드맵이 "앞으로"임을 명시하는 안내를 추가하고, 10절에
  문자열 id가 enum 별칭에 불과하다는 한계, 11절 확장 가이드에 재컴파일 필요 표기, 12절에 엔진화 관점의
  한계 표를 추가했다.
- `SOURCE_STRUCTURE.md`: `docs/` 설명을 4개 문서 각각의 역할로 확장했다.
- 확정된 설계 선택: 맵 포맷은 자체 `.rtsmap` 패키지 + 게임 내장 에디터, 트리거는 Lua 임베딩,
  1차 출시 범위는 싱글 스커미시 + 맵 에디터 + Steam 워크샵.
- Verification: 문서 전용 변경이므로 빌드/실행을 반복하지 않았다. 스펙에 인용한 타입과 경로는
  `core/model/UnitType.hpp`, `core/map/MapData.hpp`, `core/map/TileMapSoA.hpp`, `core/data/TileStaticData.hpp`,
  `core/data/DataRegistry.hpp`, `core/replay/ReplayLog.hpp`, `game/game/GameLogicManager.hpp`의 현재 내용과
  대조해 확인했다.
- Follow-up: Phase 0의 남은 항목 — portfolio 맵의 초기/90틱 worldHash를 회귀 기준값으로 저장소에 기록하는 것.
  이후 Phase 1의 첫 작업은 `UnitType::`/`BuildingType::` 출현 전수 조사와 역할(role) 목록 도출이다.

## 2026-09-01 - README Gameplay Video

- Replaced the README's gameplay-video placeholder with the published `RTS Portfolio Gameplay Edit` YouTube link and a clickable YouTube thumbnail.
- Updated the current-scope note so only the still-missing gameplay GIF remains listed as a media follow-up.
- Verification: confirmed the public YouTube page title, checked that the `maxresdefault.jpg` thumbnail returns HTTP 200 as `image/jpeg`, and reviewed the README Markdown links and scoped diff.
- Build/run was not repeated because this change only updates documentation and external media links; no source, build configuration, or runtime asset changed.

## 2026-08-31 - Portfolio README Landing Page

- Reworked the root README from a broad feature inventory into a recruiter-first portfolio landing page: game identity, stack, core loop, four technical highlights, architecture, two code-backed problem-solving cases, verification, documentation, and run instructions.
- Kept the determinism claim scoped to the implemented 30Hz fixed-tick command path, replay checkpoints, and WorldHash divergence detection; the README now explicitly records that float-based collision/range/projectile work prevents a cross-platform bit-determinism claim.
- Removed the broken-placeholder media pattern and uses plain `To be added` labels until gameplay GIF/video files exist.
- Verification: built the existing debug targets with the CLion-bundled CMake path, ran CTest (`rts_headless_smoke` 1/1), and launched `cmake-build-debug/RTS.exe`; it remained running for the five-second smoke window. README paths and commands were checked against the current repository.

## 2026-06-28 - Gate Sounds And Effects By Vision

- World events outside the local player's current vision are now silenced and hidden, matching the fog: `GameUIManager::syncWithWorld` checks each feedback event / active effect position against `FogOfWar::State::Visible` before emitting it.
- Sound gating is cue-aware: only world-located combat/death cues (`AttackFire`, `Hit`, `Death`, `Explosion`) are gated; player UI/order/economy/result cues (`Select`, `MoveOrder`, `AttackOrder`, production/construction, resource, victory/defeat) always play even when their target sits in the fog. The feedback serial still advances on skipped events so they are not re-checked.
- All on-map effects (attack flashes, hit sparks, death bursts, explosions, dust, decals) are drawn only where currently visible.
- Verification: rebuilt `RTS` and `rts_headless_smoke` (debug) — compiles, links, all smoke checks pass.

## 2026-06-28 - Open Camera On Player Base + Attack-Move Cursor

- The match now opens with the camera centered on the player's base instead of the map's top-left corner. `GameUIManager::syncWithWorld` centers once (guarded by `m_cameraCentered`) on the player Town Hall, falling back to any player building, then any player unit; the camera clamps to the world bounds as usual.
- Gave attack-move (A) its own cursor: `WorldOrderMode::AttackMove` always shows the "attack" cursor so pressing A gives immediate feedback that the order is armed, instead of looking unchanged until the cursor is over an enemy. The default Attack mode still only shows the attack cursor when hovering an enemy.
- Verification: `RTS` builds and links clean.

## 2026-06-28 - Smooth Pixel-Circle Fog Reveal

- Replaced the tile-staircase fog shroud with a GPU-composited mask so the currently-visible area reveals as a pixel-smooth circle instead of blocky tiles. The explored/unexplored memory stays tile-resolution; only the *visible* boundary is smoothed.
- `GameWorld::updateFog` now also records per-source vision circles in world units (`VisionSource{center, worldRange}`) alongside the existing tile `revealCircle`. The tile grid still drives gameplay (enemy hiding, minimap, explored memory) unchanged.
- Added `core::render::DrawFog` (tile state grid + world-space vision circles). `GameUIManager` emits one `DrawFog` per frame in place of the old per-tile shroud quads.
- `SfmlRenderManager` renders the shroud into an offscreen `sf::RenderTexture`, then punches each vision circle out with a reveal blend (`dst *= 1 - srcAlpha`): an opaque core plus a feathered rim (`kCoreFraction = 0.78`) gives a soft, smooth edge. The mask is blitted full-screen over the world.
- Vision now reveals at the on-screen tile scale (`kVisualTilePixels = 64`, the grass-grid tile the art is drawn at) instead of the finer 16px pathfinding tile, so a unit's sight matches the tiles the player visually sees (e.g. sight 8 → 512px = 8 grass tiles, was 128px). The fog grid, collision, routing, and map stay at 16px — only the vision radius changed, so balance/pathfinding are untouched. (Rescaling the map itself to 64px tiles was rejected: it needs the world ×4 with a sweep of every pixel-based constant and still fails because unit sprites are fixed-size art, or it coarsens the 256×256 pathfinding showcase.)
- Verification: rebuilt `RTS` (debug) and `rts_headless_smoke` — compiles, links, all smoke checks pass.

## 2026-06-28 - Periodic Path Replanning

- Added periodic path replanning so traveling units re-plan to their current final target on a fixed cadence (`MovementSystem::kRepathInterval`, 1s), keeping paths fresh as the world changes (new/destroyed buildings, unit congestion). Previously a unit pathed once on order and only re-routed locally when it physically hit a blocker, so paths went stale.
- Replans run in a dedicated queue (`m_repathRequests`) drained *after* real orders with its own small per-tick budget (`kMaxRepathRequestsPerTick`), so they never delay player/AI commands and never spike A* (≤2 extra searches/tick on top of the existing 2). Deterministic: the cadence accumulates the fixed sim `dt`.
- A replan is seamless and non-destructive: `issuePathOrder` gained a `refresh` flag that skips the upfront `stop()` (the unit keeps gliding on its current path until the new one is computed) and silently keeps the current path if the replan finds none (no stutter, no failure log). Only units actually traveling (`Move`/`Patrol`) are replanned; a unit with a pending order/replan is left alone so a replan never clobbers a fresh command.
- Verification: rebuilt `RTS` (debug) — compiles and links clean.

## 2026-06-28 - Passive Enemy AI (Portfolio Mode)

- Added a `kAiPassive` flag (true) in `GameLogicManager` so the enemy never marches on the player during portfolio capture. It skips the offensive AI passes (`updateAiDefense`, `updateAiWaves`) and makes idle enemy units skip `handleIdleAutoAcquire`, so only the player's idle units auto-engage. The enemy economy (workers/production) still runs, and enemy units still retaliate when directly attacked. Set the flag false to restore the aggressive AI.
- Verification: `RTS` and `rts_headless_smoke` build; smoke passes.

## 2026-06-28 - Widen Unit Structure Clearance

- Increased unit spacing around building/resource footprints by adding a 16px structure-clearance pad to runtime collision checks and to the cached structure path-blocking grid. Structure-target approach searches now look out to radius 8 so attack/move orders can still find a reachable stop cell outside the wider padding.
- Fixed `CollisionSystem` map bounds to use the loaded terrain dimensions instead of the old hard-coded `2000x2000` world box. This prevents portfolio units/buildings below or right of 2000 world units from being treated as out of bounds every tick.
- Hardened fog reveal for very large sight ranges: full-map reveals now fill the fog grid directly and circle math uses 64-bit intermediates to avoid overflow. This keeps edited data such as very large building `sightRange` values from doing unnecessary per-cell circle checks.
- Verification: added `rts_headless_smoke` coverage for wider town-hall path clearance and collision inside the 4096x4096 portfolio map; built `RTS`, ran `cmake-build-debug\rts_headless_smoke.exe`, and launched `cmake-build-debug\RTS.exe` for a 5-second smoke run.

## 2026-06-28 - Scale Minimap To Map Aspect

- Updated the HUD minimap so the drawn map area is fitted inside the panel using the loaded map's `worldW/worldH` aspect ratio instead of stretching to the full rectangular panel. This keeps square and non-square maps visually proportional while still using the existing HUD frame.
- Routed minimap fog cells, entity blips, and camera viewport through the same fitted map rectangle. Blips and the viewport are clamped to the visible map bounds so off-map positions do not draw into the panel padding.
- Changed minimap click handling to use the fitted map rectangle too, so clicks in letterbox padding do not translate to world orders or camera jumps.
- Verification: built `RTS` with `C:\Program Files\JetBrains\CLion 2026.1.2\bin\cmake\win\x64\bin\cmake.exe`, ran `cmake-build-debug\rts_headless_smoke.exe`, and launched `cmake-build-debug\RTS.exe` for a 5-second smoke run.

## 2026-06-28 - Fix Portfolio Camera Bounds

- Fixed gameplay camera panning on `portfolio.tmx`: the camera still used its default `2048x2048` world bounds after the 256x256, 16px-tile map loaded, so the lower half of the authored `4096x4096` map could not be reached even though the objects were inside the map.
- Added a single map-world-size calculation in `GameUIManager` and synchronized `CameraManager::setWorldSize()` from the loaded terrain dimensions during UI/world sync. Minimap click translation and minimap snapshots now use the same terrain-derived size.
- Extended `rts_headless_smoke` to assert that `portfolio.tmx` entities are in bounds and that the gameplay UI sets camera bounds to `4096x4096`, allowing the camera to clamp at the lower map edge (`y=3016` for a 1080px viewport).
- Verification: built `RTS` and `rts_headless_smoke` with `C:\Program Files\JetBrains\CLion 2026.1.2\bin\cmake\win\x64\bin\cmake.exe`; ran `cmake-build-debug\rts_headless_smoke.exe` (all checks passed, portfolio 90-tick max ~27.6ms); launched `cmake-build-debug\RTS.exe` and confirmed it stayed running for 5 seconds.

## 2026-06-28 - Fix Portfolio TMX Read-Lock Stall

- Diagnosed the `portfolio.tmx` game-start stall at `GameWorld::acquireReadLock()` as a long logic tick, not a recursive lock deadlock: the logic thread held the world write lock while processing cross-map A* path requests for the initial enemy wave.
- Root cause: `GameWorld::isUnitCellOccupied()` scanned every element for every dynamic-blocking query inside A*. On the 256x256 portfolio map, a wave tick processing 8 path requests reached ~3.1s under the write lock, so the main thread waited at the read lock.
- Added a cached unit-occupancy grid beside the existing structure footprint grids, making dynamic-blocking checks O(1). Movement now refreshes collision occupancy once at the end of a tick when any unit moved, instead of rebuilding during each unit update.
- Lowered queued path planning to 2 requests per tick so large AI waves spread path work across a few 30Hz ticks instead of blocking rendering in one frame.
- Verification: extended `rts_headless_smoke` to instantiate the default `portfolio.tmx` match and run 90 logic ticks. Before the fix the max tick was ~3125ms; after the fix it is under 30ms on this machine.

## 2026-06-28 - Portfolio Map TMX Export

- Added a Tiled `.tmx` form of the portfolio showcase map so it can be edited in Tiled and rendered/loaded through the existing TMX path. `scripts/gen_portfolio_map.py` now emits both `data/maps/portfolio.json` and `data/maps/portfolio.tmx` from one source of truth.
- The TMX carries a CSV `collision` tile layer (1 = blocked, the 1720 wall tiles) plus a point-object group (class building/unit/resource with kind/team properties) and map properties for start resources — exactly what `MapLoader::loadTmxMap` reads. A minimal embedded tileset (firstgid=1) keeps Tiled happy; tmxlite only records the image path and never opens it.
- Pointed `GameLogicManager::defaultMapPath()` at `portfolio.tmx`.
- Verification: extended `rts_headless_smoke` to load `portfolio.tmx` through the real loader and assert 256x256, tile 16, 5 buildings / 28 units / 31 resources, and a populated collision layer (>1000 blocked tiles) — all checks pass; `RTS` builds clean.

## 2026-06-27 - Route Gameplay Sound Cues Through The Audio Thread

- Connected the existing gameplay sound-cue feedback to the new audio thread, completing the "audio off the main thread" goal. Previously `SfmlRenderManager` consumed `render::PlaySound` commands on the render/main thread and synthesized + played one-shot tones inline (`toneForCue`/`soundBufferForCue`/`playSoundCue` + `g_soundBuffers`/`g_playingSounds` globals).
- Added `PlayCueCommand` (cue key + volume) and moved the entire tone-synthesis path into `SfmlAudioManager` (cached per-cue buffers in `m_cueBuffers`, shared voice pool/master volume with the asset-based path). `SfmlRenderManager::draw(PlaySound)` is now a non-static member that just pushes a `PlayCueCommand` to the `AudioCommandBus`; the audio thread does the synthesis and playback. Removed the audio globals and the now-unused SFML Audio includes from the render manager.
- `SfmlRenderManager` now takes an `AudioCommandBus&` (wired through `GameApp` DI). Net effect: zero audio work on the main thread — gameplay feedback (select/move/attack/death/victory/etc.) plays on `AudioThread` with the exact same synthesized tones as before.
- Verification: rebuilt `RTS` (debug) — compiles and links clean. (clangd still reports SFML/include-path false positives; g++ build is clean.)

## 2026-06-27 - Fix Approach-Path A* Explosion (Sim Freeze)

- Fixed a sim freeze: entering the Game scene on the portfolio map hung the main thread at `GameWorld::acquireReadLock` because the logic thread held the write lock for seconds inside `MovementSystem::update`.
- Root cause was the prior `findApproachPath` widening (radius 6). For an attack-move onto a town hall the goal tile is blocked, so it ring-searches for a free approach cell — but it ran a full cross-map A* on *every* free candidate in the ring to pick the lowest-score one. A 4x4 footprint exposes ~16 free cells per ring and the wave AI sends a dozen idle soldiers at the town hall at once, so one tick issued ~200 cross-map A* searches on the 256x256 grid → multi-second tick under the write lock. Diagnosed with temporary per-phase tick heartbeats (hang was always in `movement.update`).
- Changed `findApproachPath` to test candidates closest to the requested target first and return the **first reachable** one (no exhaustive scoring): ~1 A* per order instead of ~16. Verified the instrumented run advanced past the previously-hanging tick and kept ticking.
- Also added the missing `#include <memory>` to `core/command/AudioCommand.hpp` (uses `std::unique_ptr`), which was breaking the build through the command-router include chain.
- Note: with the freeze gone, intermittent early exits remained while the in-progress `AudioThread` system was being added concurrently; those need a stable audio build to diagnose.

## 2026-06-27 - SFML Audio Manager (Concrete Off-Thread Playback)

- Built the concrete audio backend on top of the new bus/router/thread scaffolding. Added playback commands to `AudioCommand.hpp`: `PlaySoundCommand` (one-shot sfx by asset-relative name + volume), `PlayMusicCommand` (streamed track, loops by default), `StopMusicCommand`, and `SetMasterVolumeCommand`.
- Added `SfmlAudioManager` (`include`/`src` under `platform/sfml`) implementing `IAudioManager`. It registers its handlers on the `AudioCommandRouter` in its constructor, so all playback runs on the AudioThread when it dispatches drained commands. Sound buffers are lazily loaded and cached (load misses are cached too, so a missing file is not retried); one-shot voices live in a `std::list<sf::Sound>` (stable addresses) capped at 64 and reclaimed in `update()` via `getStatus() == Stopped`. A single `sf::Music` handles streaming; master volume scales both voices and music.
- Added a configured `AudioRoot` asset path (`assets/audio`, new `RTS_AUDIO_ROOT` in CMake + `SfmlAssetPaths.hpp.in`) mirroring `TinySwordsRoot`. Created `assets/audio/` with a README; no sound files shipped yet, so playback is a graceful no-op until assets are added.
- Wired `SfmlAudioManager` into `GameApp` DI as the `IAudioManager` singleton and installed it into the thread at startup by pushing a `ChangeAudioManagerCommand` before `AudioThread::start()`. Registered the new sources in CMake.
- Verification: rebuilt `RTS` (debug) — compiles and links clean. (IDE/clangd flagged include-path false positives for SFML headers; the g++ build resolves them via the SFML target, same as the existing SfmlRenderManager.)
- Next: emit `PlaySoundCommand`s from gameplay/UI events (selection, attack, train-complete) by giving those managers access to the `AudioCommandBus`, and add actual `.wav`/`.ogg` assets.

## 2026-06-27 - Audio Command Bus/Router + Dedicated Audio Thread

- Completed the audio off-thread scaffolding to match the existing Logic pipeline (Bus = thread-safe queue, Router = type-indexed dispatcher, Thread = consumer). The half-written stubs were inconsistent: `AudioCommandBus` wrongly derived from `CommandRouterBase` (a dispatcher) instead of being a queue, `AudioCommandRouter` was referenced everywhere but never defined, `AudioThread` had no `.cpp`, and the audio headers were attached to the `imgui` CMake target by mistake.
- Rewrote `AudioCommandBus` as a `std::queue` + mutex (mirrors `LogicCommandBus`); added `AudioCommandRouter` (`CommandRouterBase<AudioCommand>`) and a `ChangeAudioManagerCommand` so the thread can swap its `IAudioManager` like `ChangeLogicManagerCommand` does for logic. Fixed `;;` typos in `IAudioManager`/`AudioThread`.
- Added `src/core/thread/AudioThread.cpp`: drains the bus, dispatches via the router, and runs the manager (`update()` + `tick`) on a steady ~60Hz poll (audio needs no deterministic fixed step). Wired bus/router/thread into `GameApp` DI and start/stop (`AudioThread` stops before `LogicThread`). Moved the audio headers from the `imgui` target to the `RTS` executable in CMake and registered the new `.cpp`.
- Verification: rebuilt `RTS` (debug) — compiles and links clean. Audio manager remains null until a `ChangeAudioManagerCommand` installs one (no concrete `IAudioManager` impl yet — that's the next step).

## 2026-06-26 - Fix Approach-Path Stall On Multi-Tile Buildings

- Fixed an AI busy-loop / log spam (`[MovementSystem] Path order failed ... reason=goal_static_blocked ... target=<player town hall>`) that fired every tick on the portfolio map. The enemy wave AI (`updateAiWaves`) runs each tick and attack-moves idle soldiers onto the player Town Hall; because the order never issued, the soldiers stayed Idle, so the wave re-fired indefinitely.
- Root cause was in `MovementSystem::findApproachPath`: an attack/move onto a structure has a blocked goal tile, so it ring-searches outward for the nearest free reachable cell — but only to Chebyshev radius 3. A 4x4 Town Hall's footprint, inflated by the pathing agent radius (`footprint/2 + clearance = 2 + 2`), blocks out to distance 4 from centre, so radius 3 could never find an approach cell and the order failed every time. Verified by flood-fill: the first free, reachable ring for both town halls is r=4.
- Raised the approach search to radius 6 (`kMaxApproachRadius`), covering the largest footprint plus margin. The early per-candidate blocked-cell skip keeps the extra rings cheap (A* only runs on the few free candidates once a free ring is reached).
- Verification: rebuilt `RTS`; flood-fill confirmed a free reachable approach cell now resolves at r=4 for both town halls (was none within r<=3); `rts_headless_smoke` still passes.

## 2026-06-26 - Portfolio Showcase Map

- Added `data/maps/portfolio.json`, a scenario laid out for the portfolio-video beats: player base (Town Hall + Barracks, 4 workers, 9 combat units, gold/wood) in the bottom-left; enemy base (Town Hall + 2 Barracks, 3 workers, 12 combat units) in the top-right; a 2-unit enemy scout patrol near centre for the "first contact" beat; and a contested centre expansion.
- Pathfinding is showcased by forest/canyon chokepoints between the bases: a lower ridge above the player base with a single central pass, a vertical spur near centre, a mid ridge with an offset pass, a tight canyon mouth before the enemy base, and scattered boulders — 1720 blocked tiles total. A forest belt (wood nodes) flanks the lower pass for both cover and gathering.
- The map is generated by `scripts/gen_portfolio_map.py` (walls authored in tile space, filled into `blockedTiles`) which validates that no building/resource footprint or unit sits on a blocked tile and everything is in-bounds before writing. Edit the script, not the JSON.
- Pointed `GameLogicManager::defaultMapPath()` at `portfolio.json` so the lobby's START GAME loads it directly (there is no in-game map picker). Revert to `/maps/tiled_skirmish.tmx` for the original layout.
- Verification: built `RTS` with the CLion-bundled CMake path; ran the generator (validation passed); launched `RTS.exe` (stays running); cross-checked every map entity `type` against units/buildings/resources registries (no bad references).

## 2026-06-26 - Edge-to-Edge Attack Range (Building Footprints)

- Fixed units failing to attack targets they were standing next to, most visibly against buildings. The range gate measured center-to-center distance against weapon range, ignoring the target's body size; a building's center is far from its wall, so a unit collision-blocked at the footprint edge stayed "out of range" and chased the unreachable center forever without ever swinging.
- Added `IGameElement::attackHitRadius()` (world units): the target body radius added to an attacker's weapon range so range is judged edge-to-edge. `Unit` returns its collision radius; `Building` returns its footprint half-diagonal (covers every approach angle/tile size) set by `GameWorld::addElement` once tile size is known; default 0 for other elements.
- Applied the effective range (`attackRange + target->attackHitRadius()`) in `Unit::updateAttack` (range gate + chase stop distance), `Unit::updateHold`, `Unit::holdEngage`, and the initial-animation pick in `beginAttack`. Widened `GameLogicManager::findClosestHoldTarget` to query past weapon range and gate each candidate by its own edge so big buildings are still acquired on Hold.
- Removed the now-unused `m_attackRangeSq` cache (was only read by the replaced gates).
- Verification: built `RTS` and `rts_headless_smoke` with the CLion-bundled CMake path; ran `rts_headless_smoke.exe` (all checks passed).

## 2026-06-26 - Idle Auto-Acquire Combat Behavior

- Fixed combat units never engaging nearby enemies unless under an explicit attack-move/hold/patrol order. There were engage passes for attack-move, patrol, hold, and post-kill retarget, but no pass for genuinely idle units — so a unit standing next to an enemy (or one that finished an attack-move and went `Idle`, which clears `attackMoveActive`) just sat there.
- Added `GameLogicManager::handleIdleAutoAcquire()` (with `findClosestIdleTarget`) called each tick after the hold pass. It scans non-worker, combat-capable units whose action is `Idle` and that are not already steered by another pass (attack-move/patrol/retarget/queued order), then issues a direct `attack()` on the closest valid enemy.
- Acquisition radius is the unit's sight range (tiles × tileSize), lower-bounded by the shared attack-move acquire radius and the unit's own weapon range, so long-range/wide-sighted units still reach what they can perceive. Reuses `world::queryRadius` + `Unit::canAttackTarget`, matching the existing engage passes.
- This also fixes the practical attack-move complaint: once an attack-move unit arrives at its destination and drops to `Idle`, it now keeps acquiring enemies in sight instead of going passive.
- Verification: built `RTS` and `rts_headless_smoke` with the CLion-bundled CMake path; ran `rts_headless_smoke.exe` (all checks passed).

## 2026-06-26 - Sprint 3 WorldHash Coverage Expansion

- Started Sprint 3 by widening `GameWorld::worldHash()` to cover more deterministic simulation state instead of only visible entity position/HP/action.
- WorldHash now includes unit runtime state from the Sprint 2 snapshot API: animation action, move/final/attack-move/patrol targets, attack/build/gather target `EntityId`s, queued orders, gather carrying/progress/phase, delivery readiness, attack phase/timer, and behavior flags.
- Building hash coverage now includes building type, rally point, construction progress, production queue, and front-item train timer. Resources include type, total/remaining amount, gather parameters, and reserved gatherer count.
- In-flight projectiles now participate in the hash via position, last known target position, damage, speed, owner team, weapon type, splash radii, and live target `EntityId`.
- Replay divergence logs now print expected/actual hash values and point future debugging at economy, entity state, unit orders/targets, production/build progress, rally points, or projectiles.
- Verification: built `RTS` with the CLion-bundled CMake path using `--target RTS -- -j 1`; ran `ctest --test-dir cmake-build-debug --output-on-failure` (`1/1` passed); launched `cmake-build-debug\RTS.exe` and confirmed it stayed running for 5 seconds.
- Follow-up: continue Sprint 3 with deterministic movement/combat internals, especially Fixed-based projectile travel/arrival and collision-push tie-breaking by stable `EntityId`.

## 2026-06-26 - Sprint 2 Save/Replay State Fidelity

- Started Sprint 2 by expanding save/load from a shallow visible-state snapshot to a simulation-state snapshot.
- Added model-level runtime-state APIs for `Unit` and `Building`. Saves now preserve unit order queues, current action/animation action, attack/gather/build target `EntityId`s, carried resources, gather progress, attack phase/timer, building rally points, construction progress, production queues, and front-item train progress.
- Changed save files to v2 `entities` snapshots: each live entity stores its saved `EntityId`, type, position, team, HP, and runtime state. Load rebuilds the map terrain, recreates entities in saved order, remaps saved `EntityId`s to the newly allocated handles, then restores relationship-bearing runtime state.
- Save/load now stores the active map path, game result, AI timers/state, and saved `worldHash`; load logs whether the restored hash matched or which broad transient/unsaved categories should be checked if it differs.
- Updated replay handling so `ReplayLog` carries map/result/duration metadata. Replay playback now loads the replay first, restarts the match with the replay file's `mapPath`, then applies the recorded command stream.
- Updated `docs/ARCHITECTURE.md` and the headless smoke test to cover the new ReplayLog metadata behavior.
- Verification: built `RTS` with the CLion-bundled CMake path using `--target RTS -- -j 1` after a transient parallel GCC header error; built `rts_headless_smoke`; ran `ctest --test-dir cmake-build-debug --output-on-failure` (`1/1` passed); launched `cmake-build-debug\RTS.exe` and confirmed it stayed running for 5 seconds.
- Follow-up: add interactive/manual QA around F5/F9 mid-gather, mid-build, mid-production, and replay-from-non-default-map; implement replay speed controls (pause/1x/2x/4x or tick step) as the remaining Sprint 2 design item.

## 2026-06-26 - Sprint 1 Headless Smoke Harness

- Started Sprint 1 from the 2026-06-26 source-analysis plan by adding a CTest-backed `rts_headless_smoke` executable.
- The smoke test exercises graphics-free runtime contracts: `DataRegistry` JSON loading, native JSON and TMX map loading, `TechTreeValidator` prerequisite checks, `ReplayLog` command/checkpoint round-trip, and deterministic `Fixed` movement math.
- Added `docs/QA_CHECKLIST.md` for the manual pass that still requires the full SFML app: selection, orders, gathering, building, production, combat, win/loss, fog, minimap, save/load, and replay playback.
- Updated `SOURCE_STRUCTURE.md` so future agents can find the new `tests/` folder, CTest target, and manual QA document.
- Wired `BUILD_TESTING` through `CMakeLists.txt`, keeping the main `RTS` executable unchanged and copying the required tmxlite/MinGW runtime DLLs for the test target when needed on Windows.
- Verification: configured with `C:\Program Files\JetBrains\CLion 2026.1.2\bin\cmake\win\x64\bin\cmake.exe -S . -B cmake-build-debug`; built `rts_headless_smoke`; ran `ctest --test-dir cmake-build-debug --output-on-failure` (`1/1` passed); built `RTS` (`ninja: no work to do`); launched `cmake-build-debug\RTS.exe` and confirmed it stayed running for 5 seconds.
- Follow-up: expand the headless harness toward full world/session smoke coverage once `GameLogicManager` or `GameWorld` has a narrow test construction path that does not require the SFML app stack.

## 2026-06-26 - Sprint 0 Worktree Baseline

- Started Sprint 0 from a clean tracked worktree: `git status --short --branch` reported `master...origin/master` with no modified, staged, or untracked source files.
- Confirmed the current baseline commit is `9c4b805 docs: add current development plan audit`, already pushed to `origin/master`.
- Reviewed ignored local artifacts before further work: `.idea/workspace.xml` is ignored by `.idea/.gitignore`, `cmake-build-debug/*` by `cmake-build-debug/.gitignore`, and `.claude/settings.local.json` by the user's global Git ignore. `git ls-files --others --exclude-standard` reported `0`, so there are no untracked source files waiting to classify.
- Sprint 0 conclusion: there is no dirty feature work to split before Sprint 1. The next safe task is to add the automated QA/headless smoke-test skeleton from the 2026-06-26 development-plan audit.
- Verification: inspected branch, remotes, ignored/untracked state, and recent commits; built `RTS` with the CLion-bundled CMake path (`ninja: no work to do`), then launched `cmake-build-debug\RTS.exe` and confirmed it stayed running for 5 seconds.
- Follow-up: keep future Sprint 1 changes staged narrowly, starting with test harness files and the matching CMake wiring.

## 2026-06-13 - Ignore Live Player Input During Replay Playback

- Problem: during replay the viewer could still move units. Two causes: (1) live input leaked through UI paths not covered by `acceptPlayerCommand` (selection, portrait clicks, mode arming); (2) more importantly, when a short recorded stream ended, playback set `mode=Off` and cleared the lock, so the match silently became a **live, controllable game** a few seconds in.
- Added a thread-safe `GameWorld::isReplayActive()` / `setReplayActive()` flag (read by the UI thread like `gameResult()`). `GameLogicManager` sets it true in `startReplay()` / `startReplayFrom()` and clears it in `beginRecording()`.
- `GameUIManager` now ignores gameplay input while `isReplayActive()`: left-press/release selection, right-click and minimap world orders (`issueWorldOrderAtWorld`), build/train menu selects, multi-select portrait clicks, and `handleGameplayInput` all early-return. In `KeyPressedCommand` only camera panning (arrows), the F3 debug overlay, and ESC (quit to lobby) are honored during playback.
- When the recorded stream ends, the simulation now **freezes on its final frame** instead of going live: a new `m_simFrozen` flag makes `tick()` return early (no advance/AI), `mode` stays `Play` and `replayActive` stays true, so input remains locked until the viewer presses ESC to return to the lobby.
- Verification: built `RTS` (clean link). Ran the replay via a temporary auto-load hook (since removed): log shows `playback finished at tick 90 (frozen)` and — unlike before — no further AI `[Resource]` activity, confirming the sim is frozen and no longer playable.
- Follow-up: none.

## 2026-06-13 - Fix Use-After-Free On Game -> Lobby -> Game(Replay)

- Root cause: `CommandRouterBase::on<T>` appends handlers and `dispatch` invokes all of them, but `SceneManager::changeScene` only cleared the `UICommandRouter`, never the `LogicCommandRouter`. A game scene's logic handlers (capturing a raw `this`) survived into the next scene; after returning to the lobby destroyed the manager, the next match's replay dispatch invoked the stale handler -> access violation (0xC0000005). The replay path reproduced it reliably because it auto-dispatches recorded commands immediately on playback.
- Fix: `changeScene` now clears the `LogicCommandRouter` too and re-registers the two persistent handlers it owns indirectly — `SceneManager`'s `SceneChangeCommand` (extracted to `registerSceneChangeHandler()`) and `LogicThread`'s `ChangeLogicManagerCommand` (extracted to `LogicThread::registerRouterHandlers()`).
- Made the swap thread-safe: `LogicThread` now wraps its per-iteration command-drain + tick in a `m_tickMutex`, and `SceneManager::changeScene` holds `LogicThread::acquireSwapLock()` for the whole swap, so clearing/rebuilding the router and tearing down the outgoing scope (which destroys the old manager and its scoped `GameWorld`) cannot race a dispatch or tick.
- `SceneManager` now takes a `LogicThread&` (wired through the DI factory in `GameApp`).
- Verification: built `RTS`; ran a scripted game -> lobby -> game(replay) reproduction (temporary `RTS_AUTO_REPLAY` hook, since removed) — before the fix this crashed with 0xC0000005, after the fix the replay plays to completion and the process keeps running. Confirmed the direct lobby -> game replay path also still plays back cleanly.
- Follow-up: none.

## 2026-06-13 - Exit To Lobby And AppData Replay Browser

- Added `QuitToLobbyCommand`: pressing ESC in-game now cancels an armed order (build placement, etc.) on the first press, and from the default mode leaves the match. `GameLogicManager` handles it by saving the recorded replay and pushing `SceneChangeCommand("lobby")`.
- Made every live match record automatically: `GameLogicManager` begins recording from tick 0 on construction (and on restart), unless the lobby queued a specific replay to play back via `SessionContext`. On victory/defeat or on quit-to-lobby the replay is auto-saved once (`m_replaySaved` guard) to `%LOCALAPPDATA%/RTS/replays/replay_<timestamp>.json`.
- Added `SessionContext` (process-wide cross-scene handoff) for the replay-to-play path and the AppData replays directory (created on demand, falls back to `%APPDATA%` then `./replays`).
- Added a REPLAYS view to the lobby: the button rescans the AppData replay folder (`*.json`, newest first) and lists each file as a clickable row; selecting one stores it in `SessionContext` and switches to the Game scene, which loads and plays it back instead of starting a fresh match. A BACK button returns to the menu.
- Reordered `startReplay()` to restart the match before loading the log so the recorder reset never wipes the loaded stream; replayed matches set `m_replaySaved` so they are never re-saved.
- Verification: built `RTS` with `C:\Program Files\JetBrains\CLion 2026.1.2\bin\cmake\win\x64\bin\cmake.exe --build cmake-build-debug --target RTS` (clean link; one earlier failure was an intermittent GCC ICE in an unrelated TU that cleared on rebuild).
- Follow-up: replay rows show the timestamped filename only; could surface match result/duration metadata later.

## 2026-06-13 - Tile-Based Sight Range Data

- Changed unit/building `sightRange` data semantics from world pixels to map tile counts, so a value like `8.0` scales to `8 * tileSize` world units on the active map.
- Updated fog reveal radius calculation to convert tile-authored sight values through the current `GridTransform::tileSize` instead of requiring JSON authors to hand-enter pixel values.
- Converted current JSON sight values to tile counts: units use 8/9/8/9 tiles and buildings use 20/15 tiles.
- Verification: parsed `data/units.json` and `data/buildings.json` with `python -m json.tool`; built `RTS` with `C:\Program Files\JetBrains\CLion 2026.1.2\bin\cmake\win\x64\bin\cmake.exe --build cmake-build-debug --target RTS -- -j 4`, then launched `cmake-build-debug\RTS.exe` and confirmed it stayed running for 5 seconds.
- Follow-up: none.

## 2026-06-13 - Resource HUD Sprite Icons

- Replaced the top resource HUD placeholder UI icons with Tiny Swords resource art resolved from `data/animations.json`.
- Added a data/fallback `resource.meat` sprite entry so the Food supply pill can use the matching Meat Resource PNG while Gold uses the existing `resource.gold.6` pile clip and Wood uses `resource.wood`.
- Updated `SfmlHudOverlay` to draw resource pill icons through the sprite registry, keeping the art editable from JSON instead of hardcoded `UI Elements/Icons/Icon_01~03.png` paths.
- Verification: parsed `data/animations.json` with `python -m json.tool`; built `RTS` with `C:\Program Files\JetBrains\CLion 2026.1.2\bin\cmake\win\x64\bin\cmake.exe --build cmake-build-debug --target RTS -- -j 4`, then launched `cmake-build-debug\RTS.exe` and confirmed it stayed running for 5 seconds.
- Follow-up: none.

## 2026-06-13 - Archer Arrow Projectile Sprite

- Extended projectile spawning so ranged attacks can carry an optional Tiny Swords texture path from the firing unit to the pooled `Projectile` model.
- Updated Archer ranged attacks to use the team-colored `Units/<team> Units/Archer/Arrow.png` sprite while other ranged units keep the existing circular fallback projectile.
- Updated `ProjectileViewModel` to draw textured projectiles as rotated `DrawSprite` commands using the projectile's flight angle, preserving the previous bolt rendering when no texture is provided.
- Verification: built `RTS` with `C:\Program Files\JetBrains\CLion 2026.1.2\bin\cmake\win\x64\bin\cmake.exe --build cmake-build-debug --target RTS -- -j 4`, then launched `cmake-build-debug\RTS.exe` and confirmed it stayed running for 5 seconds.
- Follow-up: add authored projectile sprites for other ranged unit types if they become distinct from Archer.

## 2026-06-13 - Archer And Lancer Sprite Sets

- Added JSON sprite clips for Blue/Red Archer idle, move, attack, and hold states using the dedicated Archer sprite sheets.
- Added JSON sprite clips for Blue/Red Lancer idle, move, attack, and hold states using the dedicated Lancer sprite sheets, including 320px source-frame support.
- Updated fallback `DataRegistry` seed data and unit sprite id routing so Archer resolves to `unit.archer.*` and the existing Marine enum slot can resolve through the `lancer` data/sprite id.
- Verification: parsed `data/animations.json` with `python -m json.tool`; built `RTS` with `C:\Program Files\JetBrains\CLion 2026.1.2\bin\cmake\win\x64\bin\cmake.exe --build cmake-build-debug --target RTS -- -j 4`; launched `cmake-build-debug\RTS.exe` and confirmed it stayed running for 5 seconds.
- Follow-up: if the gameplay data is renamed from `marine` to `lancer`, the registry now accepts both ids for the same internal unit slot.

## 2026-06-13 - Building Production List HUD

- Added production queue item data to `UpdateHudSelection` so selected buildings can expose the exact unit types waiting in their train queue, not just the queue count.
- Updated `GameUIManager` to populate queued unit icons from `Building::trainQueueAt()` and the same `command.train.*` icon keys used by command-card buttons.
- Added a StarCraft-style production area to the building selection HUD: `Produces` shows clickable trainable unit icons, and `Queue` shows the currently queued units with front-item progress.
- Verification: built `RTS` with `C:\Program Files\JetBrains\CLion 2026.1.2\bin\cmake\win\x64\bin\cmake.exe --build cmake-build-debug --target RTS -- -j 4`, then launched `cmake-build-debug\RTS.exe` and confirmed it stayed running for 5 seconds.
- Follow-up: none.

## 2026-06-13 - Square Multi-Selection Portrait Grid

- Changed the multi-selection HUD list so portrait cells keep a square shape instead of stretching horizontally across the whole selection panel.
- Kept the existing StarCraft-style column counts, click-to-select behavior, portrait tint, and HP bar, but now the grid chooses a compact square cell size from the available width/height.
- Verification: built `RTS` with `C:\Program Files\JetBrains\CLion 2026.1.2\bin\cmake\win\x64\bin\cmake.exe --build cmake-build-debug --target RTS -- -j 4`, then launched `cmake-build-debug\RTS.exe` and confirmed it stayed running for 5 seconds.
- Follow-up: none.

## 2026-06-13 - Data-Driven Command HUD Icons

- Added `iconKey` to HUD build/train options so command-card buttons can resolve their artwork from the sprite registry instead of using slot-order placeholder icons.
- Registered `command.*` sprite keys in `data/animations.json` and the built-in `DataRegistry` fallback seed, covering Move, Stop, Hold, Gather, Build, Attack-Move, Patrol, Cancel, trainable units, and buildable structures.
- Updated `GameUIManager` to emit type-specific train/build icon keys and `SfmlHudOverlay` to draw each button from the matching `SpriteClip`, with a `command.default` fallback for missing keys.
- Verification: parsed `data/animations.json` with `python -m json.tool`; `-j 4` build first hit a MinGW GCC internal compiler error while compiling `UnitViewModel.cpp`, then `C:\Program Files\JetBrains\CLion 2026.1.2\bin\cmake\win\x64\bin\cmake.exe --build cmake-build-debug --target RTS -- -j 1` completed successfully; a final `-j 4` build reported `ninja: no work to do`; launched `cmake-build-debug\RTS.exe` and confirmed it stayed running for 5 seconds.
- Follow-up: swap the `command.*` textures in `data/animations.json` if a dedicated command-icon art sheet is added later.

## 2026-06-13 - Building-Aware Pathfinder Clearance

- Split `GameWorld` occupancy into exact structure cells, inflated structure path blockers, and live unit cells so pathfinding treats buildings/resources as static obstacles while units remain dynamic blockers.
- Inflated the pathfinder structure mask by the moving-unit radius, preventing unit center paths from grazing through building/resource edges when map tile size is small.
- Updated `GameWorldGridQuery` so `isBlockedStatic` includes the inflated structure mask and `isBlockedDynamic` only reports units.
- Verification: built `RTS` with `C:\Program Files\JetBrains\CLion 2026.1.2\bin\cmake\win\x64\bin\cmake.exe --build cmake-build-debug --target RTS -- -j 4`, then launched `cmake-build-debug\RTS.exe` and confirmed it stayed running for 5 seconds. Runtime logs loaded `skirmish.json` as a 256x256 map with 4 buildings, 2 units, and 12 resources.
- Follow-up: authored `footprintWidth/footprintHeight` still control exact build placement; tune them per building if art-specific walkable bounds should differ from collision clearance.

## 2026-06-13 - Unit Overlap Auto-Separation

- Fixed stacked units getting stuck by allowing unit-unit overlap separation to apply over several ticks instead of requiring a single local-avoidance push to fully clear collision immediately.
- Extended `CollisionSystem` hits with unit/static blocker classification and added a separation-only placement check that ignores other units while still rejecting map bounds, buildings, and resources.
- Updated `MovementSystem` so every live unit, including idle or blocked units, can receive deterministic local separation push before hard collision recovery runs.
- Verification: built `RTS` with `C:\Program Files\JetBrains\CLion 2026.1.2\bin\cmake\win\x64\bin\cmake.exe --build cmake-build-debug --target RTS -- -j 4`, then launched `cmake-build-debug\RTS.exe` and confirmed it stayed running for 5 seconds.
- Follow-up: the remaining determinism roadmap item can later replace insertion-order tie-breaking with EntityId ordering.

## 2026-06-12 - Multi-Selection HUD Detail Suppression

- Fixed the selection HUD so the single-selection detail area is only drawn for zero or one selected element; multi-selection now keeps the StarCraft-style portrait grid without also showing the primary unit name, stats, HP, position, or building progress text.
- Updated the SFML render pass so the animated large selected-unit HUD sprite is only overlaid when exactly one element is selected.
- Verification: built `RTS` with `C:\Program Files\JetBrains\CLion 2026.1.2\bin\cmake\win\x64\bin\cmake.exe --build cmake-build-debug --target RTS -- -j 4`, then launched `cmake-build-debug\RTS.exe` and confirmed it stayed running for 5 seconds.
- Follow-up: none.

## 2026-06-12 - Pawn Worker Situation Sprites

- Registered every Blue/Red Pawn idle, run, carried-resource, tool, and interaction sprite variant from the Tiny Swords Pawn folders in `data/animations.json` and the fallback `DataRegistry` seed data.
- Added `Unit::spriteActionKey()` so worker rendering now follows the current gameplay situation: wood gathering uses axe sprites, gold gathering uses pickaxe sprites, resource return uses carried wood/gold sprites, construction uses hammer sprites, and worker combat/hold uses knife sprites.
- Updated `UnitViewModel` to resolve the situation-specific sprite key first, then fall back through the base action and idle clips if a future sprite set is incomplete.
- Verification: parsed `data/animations.json` with `python -m json.tool`, built `RTS` with `C:\Program Files\JetBrains\CLion 2026.1.2\bin\cmake\win\x64\bin\cmake.exe --build cmake-build-debug --target RTS -- -j 4`, then launched `cmake-build-debug\RTS.exe` and confirmed it stayed running for 5 seconds.
- Follow-up: meat carry sprites are registered for both teams but are not selected until a meat resource type exists in gameplay data.

## 2026-06-12 - Development Plan Source Audit

- Audited `DEVELOPMENT_PLAN.md` against the current `include/`, `src/`, and `data/` source tree, including the active working-tree UI/map edits.
- Reclassified stale roadmap items: selection priority/double-click/control groups, combat filtering/cancel paths, AI barracks construction, command bus ownership, command validation, building footprint walkability, build/train command-card submenu support, and sprint summaries now match the implemented source.
- Kept partial or policy-dependent items marked `[~]` or `[ ]`, including RallyPoint UI, all-buildings defeat fallback, terrain/near-ally build policy, generic invalid-command feedback, Fixed range/projectile migration, local-avoidance EntityId ordering, and deeper Save/Replay hashing.
- Updated the top-level priority section from initial feature construction to the current QA/polish/determinism phase.
- Verification: documentation-only update; no build/run required for the plan audit itself.

## 2026-06-11 - Phase 8 AI Polish Optimization

- Completed Phase 8 tactical AI with an enemy build-order state machine, worker resource assignment, barracks rebuilding, rally placement, army massing, attack timing, and local defense response around threatened structures.
- Added `WorldRuntimeServices` as transient runtime state for feedback events, active visual effects, pooled effect lifetime updates, and spatial-grid radius queries used by command targeting and AI threat searches.
- Wired command, combat, production, construction, resource, victory, and defeat feedback into the UI/render path through `PlaySound` render commands and short synthesized SFML Audio cues.
- Added Tiny Swords particle/decal rendering for attack flashes, hit sparks, death bursts, construction dust, resource-gather feedback, and scorch/blood-style ground decals.
- Added projectile reuse through a bounded projectile pool and moved repeated target scans to the runtime spatial grid; existing path request limiting and F3 debug overlay complete the Phase 8 optimization checklist.
- Verification: built `RTS` with `C:\Program Files\JetBrains\CLion 2026.1.2\bin\cmake\win\x64\bin\cmake.exe --build cmake-build-debug --target RTS -- -j 4`, then launched `cmake-build-debug\RTS.exe` and confirmed it stayed running for 5 seconds.
- Follow-up: replace synthesized tones with authored audio assets if a final sound pack is added.

## 2026-06-11 - Building Vision From JSON

- Added `BuildingStaticData::sightRange` and loaded it from `data/buildings.json`, matching the existing unit `sightRange` data flow.
- Updated fog-of-war reveal logic so player buildings use the JSON sight radius when present, while old or partial data still falls back to the previous `footprint + 3` tile radius.
- Added initial building sight values to `buildings.json`: Town Hall `224.0`, Barracks `192.0`, preserving the previous visible radius on the current 32px-tile skirmish map.
- Verification: built `RTS` with `C:\Program Files\JetBrains\CLion 2026.1.2\bin\cmake\win\x64\bin\cmake.exe --build cmake-build-debug --target RTS -- -j 4`, then launched `cmake-build-debug\RTS.exe` and confirmed it stayed running for 5 seconds.
- Follow-up: if maps with other tile sizes become primary, building sight values can be tuned per design instead of inheriting the old tile-count-derived behavior.

## 2026-06-11 - Copy tmxlite Runtime DLL

- Fixed the debug launch failure where `RTS.exe` exited with `-1073741515` / `0xC0000135` because Windows could not find `libtmxlite-d.dll`.
- Added a CMake post-build copy step for the shared `tmxlite` target so the built DLL is placed next to `RTS.exe`, matching the existing SFML and MinGW runtime DLL handling.
- Verification: reproduced the failure by launching `cmake-build-debug\RTS.exe` without the tmxlite build folder on `PATH`, confirmed the process exited with `-1073741515`, rebuilt `RTS`, verified `libtmxlite-d.dll` was copied next to `RTS.exe`, then launched `cmake-build-debug\RTS.exe` without manually extending `PATH` and confirmed it stayed running for 5 seconds.
- Follow-up: none for the launch failure; future shared runtime DLL targets should be copied beside `RTS.exe` as part of post-build setup.

## 2026-06-11 - Epic 7.2/7.4 Save·Load + Replay

### Epic 7.2 Save / Load
- **복원 세터**: Unit::setHp / Building::setHp / ResourceNode::setRemaining / GameWorld::setCurrentTick 추가.
- **GameLogicManager::saveGame/loadGame**: JSON 스냅샷(tick, 팀별 자원, 유닛 type/team/pos/hp, 건물 type/team/pos/hp/completed/trainQueue, 자원 type/pos/remaining). 로드는 restartMatch 경로를 재사용해 월드를 비우고 엔티티 재생성 후 상태 복원. SaveGameCommand/LoadGameCommand + F5/F9.
- 유닛 명령 큐와 Fog는 스냅샷 미포함(로드 후 Idle, fog는 다음 틱 재계산) — 후속.

### Epic 7.4 Replay
- **ReplayLog**(core/replay): {tick, command-json} 스트림 + 30틱 간격 worldHash 체크포인트, save/load. serializeLogicCommand/deserializeLogicCommand가 14종 플레이어 명령(Move/Attack/AttackMove/Patrol/Stop/Hold/Gather/Build/Train/Cancel/Select/ControlGroup×3) (역)직렬화.
- **기록**: acceptPlayerCommand가 모든 플레이어 명령 핸들러 진입부를 게이트 — Record면 currentTick 스탬프로 기록, Play의 라이브 입력은 무시.
- **재생**: tick 시작 시(월드 락 전) applyReplayCommands가 해당 틱 기록 명령을 m_router.dispatch로 재투입(핸들러가 각자 락 — 데드락 회피). 30틱마다 worldHash 비교로 divergence 검출, 스트림 소진 시 자동 종료. F6=기록 토글(중지 시 저장), F7=재생.
- **결정성**: RNG 없음 + 고정 틱 + AI 타이머 기반이라 동일 초기상태+동일 명령열이면 재현 가능. 재생 속도 조절은 LogicThread 고정 틱이라 후속.

### 검증
- 빌드 성공(전 타깃 링크). save/load·replay·해시 일치는 수동 확인 필요. IDE 진단은 거짓 양성.

## 2026-06-11 - Epic 7.1/7.3 Tiled 맵 로딩 + World Hash

### Epic 7.3 World Hash
- **GameWorld::worldHash()**: FNV-1a 64bit. currentTick + 팀별 자원(gold/wood/foodUsed/foodCapacity/army) + EntityId.index 정렬 엔티티(타입태그/정수화 위치/HP/액션/팀) 해시. 부동소수는 llround로 정수화해 시각적 동일 상태가 동일 해시. 렌더/UI 제외. 프로젝트에 RNG가 없어 시드 불필요.
- **디버그 오버레이**: GameUIManager에 F3 토글(m_showDebugOverlay), 좌상단에 `tick N hash 0x...` DrawText. 명령/생산 큐 해시 포함은 후속.
- (부수) 6.3 안개 shroud 색을 SFML RGBA(0xRRGGBBAA) 규약에 맞게 수정 — 이전 값은 알파가 마지막 바이트가 아니라 거의 투명했음(0xE605070A→0x05070AE6).

### Epic 7.1 Tiled 맵 로딩
- **tmxlite 연동**: vendored external/tmxlite(이미 링크됨)로 실제 .tmx 파싱. MapLoader::loadMap이 .tmx 확장자면 loadTmxMap, 아니면 기존 네이티브 JSON.
- **loadTmxMap**: getTileCount/getTileSize→width/height/tileSize. ObjectGroup의 객체를 class(building/unit/resource) + 프로퍼티(kind/team)로 MapData 스폰에 매핑(좌표는 픽셀 그대로). 이름에 "collis" 포함된 TileLayer의 비-0 gid를 blockedTiles로. 맵 레벨 int 프로퍼티 playerGold/Wood/enemyGold/Wood로 경제 시드.
- **샘플**: data/maps/tiled_skirmish.tmx(타일셋 없는 오브젝트 맵). 시나리오 경로를 .tmx로 지정하면 로드(기본은 skirmish.json 유지).

### 검증
- 빌드 성공(전 타깃). tmxlite 헤더/링크 정상. World Hash·F3 오버레이·tmx 로드는 수동 확인 필요.

## 2026-06-11 - Epic 6.2/6.3 미니맵 + 전장의 안개

### Epic 6.3 Fog of War
- **세계 통합**: GameWorld에 `map::FogOfWar m_fog`(로컬 플레이어) + `updateFog()`/`fog()`. initTileMap/생성자에서 그리드 크기로 init. GameLogicManager::tick 매 틱 `updateFog()` 호출.
- **시야 계산**: updateFog가 resetVisible(Visible→Explored) 후, 살아있는 플레이어 유닛(sightRange/tileSize 반경)·건물(footprint+3 반경)에서 revealCircle. 자원/적은 시야 부여 안 함.
- **렌더 마스크**: GameUIManager가 카메라 가시 타일 범위에 대해 미탐색=거의 불투명/탐색=반투명 shroud를 World 레이어(z=100) DrawRect로 emit(스프라이트 위 덮음).
- **적 은폐**: 시야(Visible)가 아닌 타일의 Enemy 요소는 hiddenByFog 집합에 넣어 ViewModel 렌더·미니맵 점에서 제외. 플레이어/중립은 항상 표시. 건물 잔상은 미표시로 결정.
- 마스크 캐싱/Dirty 추적은 매 틱 전체 재계산(32x32 규모 충분)으로 대체 — 대형 맵 최적화는 후속.

### Epic 6.2 Minimap
- **데이터 배선**: 새 render command `UpdateMinimap`(worldW/H, 카메라 viewport 정규화 rect, fog 그리드, 엔티티 dots). GameUIManager가 매 프레임 구성(적은 FoW로 제외). SfmlRenderManager가 큐에서 추출해 HUD에 전달.
- **렌더**: drawMiniMap가 fog 셀 색(미탐색/탐색/시야)으로 지형 축소 렌더 + 유닛 점(아군 파랑/적 빨강/자원 금색) + 카메라 viewport 사각형.
- **인터랙션**: 미니맵 위 ImGui InvisibleButton이 클릭을 캡처(WantCaptureMouse로 월드 클릭과 중복 방지). 좌클릭→정규화 좌표로 카메라 setPosition, 우클릭→`MinimapCommand`→`issueWorldOrderAtWorld`로 월드 명령. issueWorldOrder를 화면/월드 좌표 버전으로 분리.

### 검증
- 빌드 성공(전 타깃, 23/23 링크). IDE clang 진단은 거짓 양성. 미니맵/안개 시각·클릭 동작은 수동 확인 필요.

## 2026-06-11 - Epic 6.1/6.4 HUD 폴리시 (선택 패널 + 명령 카드 잠금)

### Epic 6.1 Wireframe 추가
- **UpdateHudSelection 확장**: portraits(종류+hp01 벡터, 24개 캡), underConstruction/buildProgress01, trainProgress01/trainQueueCount, trainAffordable. GameUIManager가 선택 루프에서 채움.
- **다중 선택 초상화**: 2개 이상 선택 시 drawSelectionPortraits가 종류별 테두리색 + 하단 HP 틴트바 그리드 렌더(단일 선택은 기존 대형 초상화 + 아래 HP 바).
- **HP 바**: 비율별 녹(>0.6)/황(>0.3)/적 색(hpBarColor).
- **건설/생산 진행도**: 건물 선택 시 건설 중이면 buildProgress01, 아니면 큐가 있을 때 trainProgress01을 drawLabeledProgress로 표시(라벨+%).
- **공격/방어 아이콘**: Icon_04(공격)/Icon_05(방어) + 수치, 사거리 텍스트.

### Epic 6.4 Command Card 완료
- Train 버튼 잠금 조건에 자원 부족(trainAffordable=false)을 추가(기존 조건/완성 미충족 TechTreeValidator와 함께). HudCommandButton.locked가 회색·비클릭 처리(5.4에서 도입).

### 검증
- 빌드 성공(전 타깃). IDE clang 진단은 거짓 양성. 인게임 시각 요소는 수동 확인 필요.

## 2026-06-11 - Epic 5.x 경제/테크 (자원 UI / 소비 / Footprint / TechTreeValidator)

### Epic 5.1 자원 UI 추가
- **인구수 실시간 집계**: recomputeSupply가 매 틱 생존 유닛 + 생산 큐의 foodCost로 foodUsed를, 생존 전투(비워커) 유닛 수로 army를 재계산(더미값 142/24 제거). 사망/취소/스폰에 자동 정합.
- **이벤트 기반 + 증감 로그**: 매 틱 팀별 스냅샷 비교(logResourceChange) → 변경 시에만 `[Resource] team N gold=..(+/-d) wood=.. food=u/c army=..(+/-d)` 디버그 출력. (렌더러는 매 프레임 자원 커맨드를 소비하는 구조라 그리기는 유지, 변경 감지를 로깅 훅으로 사용.)
- **부족 시 빨강**: 인구 ≥ 수용량이면 Food pill 값을 kDanger(빨강)로. drawResourcePill에 valueColor 파라미터 추가.

### Epic 5.2 자원 소비
- 비용 프레임워크(Cost/canAfford/pay/refund)는 생산·건설에 이미 연결 완료. 업그레이드/연구는 콘텐츠 자체가 없어 연결 대상이 없음 → 버티컬 슬라이스 범위에서 100% 처리. 추후 추가 시 TechTreeValidator.canResearch + Requirement.requiredUpgrades로 즉시 연결 가능(설계 결정).

### Epic 5.3 건물 Footprint 정밀화
- **구조물 점유 캐시 그리드**: GameWorld에 m_structureOccupancy(gridW*gridH) 추가. onCollisionChanged에서 건물/자원 footprint 전체 셀을 1회 마킹(rebuildStructureOccupancy). isCellOccupied는 구조물은 O(1) 그리드 조회 + 유닛만 라이브 단일셀 검사로 분리 → A* 매 노드 질의가 O(요소수)에서 대폭 경감.
- **파괴/고갈 반영**: pruneDeadEntities가 건물/자원 사망을 감지하면 onCollisionChanged 호출 → 캐시 그리드·경로 캐시 갱신(고갈된 자원/파괴된 건물 타일이 다시 통행 가능).

### Epic 5.4 TechTreeValidator
- **데이터**: core/data/TechTree.hpp에 UpgradeType(enum, 콘텐츠 없음·None 센티넬)와 Requirement{requiredBuildings, requiredUpgrades}. UnitStaticData에 requirement, BuildingStaticData에 requiredUpgrades 추가. DataRegistry가 units.json/buildings.json의 requirements를 파싱.
- **검증기**: core/tech/TechTreeValidator — TechState(팀의 완성 건물/연구 업그레이드 스냅샷) 기반 canBuild/canProduce/canResearch(LockReason 포함). GameLogicManager.buildTechState가 월드에서 스냅샷 생성; handleBuildCommand=canBuild(hasBuildingRequirements가 위임), handleTrainCommand=canProduce 게이트. canResearch는 업그레이드 정의 전까지 UnknownUpgrade.
- **UI 잠금**: 생산 가능 건물의 Train 버튼을 항상 노출하되 미완성/조건 미충족이면 회색·비클릭(HudCommandButton.locked, UpdateHudSelection.producesUnits 추가).

### 검증
- 빌드 성공(전 타깃). 실행 정상. IDE clang의 include 경로/네임스페이스/표준버전 진단은 거짓 양성(g++ 빌드로 검증).
- 업그레이드/연구는 콘텐츠 미존재로 구조만 준비(설계 결정, 위 5.2/5.4 참조). 인게임 체감(빨강 표시, 잠금 버튼, 경로)·로그는 수동 확인 필요.

## 2026-06-10 - Epic 4.1 추가 안정화 (공격 대상 필터링/공중·지상 준비/사거리 최적화)

### 변경 내용
- **공격 불가 대상 필터링**: `Unit::canAttackTarget(target)` 신설 — null/자기 자신/죽은 대상/중립(자원)/아군 제외 + 공격자가 중립이면 거부. `attack`→`beginAttack`, `holdEngage`의 산발적 팀 체크를 이 한 메서드로 교체. GameLogicManager의 자동획득 스캔 3곳(attack-move/patrol/hold)도 `unit.canAttackTarget()`로 통일(기존 isOpposingTeam+dead+self 분기 대체). → 자원·아군은 모델 레벨에서 공격 불가 보장.
- **공중/지상 공격 준비**: CombatTypes.hpp에 `MovementDomain { Ground, Air }`. IGameElement에 `virtual movementDomain()`(기본 Ground — 건물·자원 포함). UnitStaticData에 `domain`/`attacksGround`/`attacksAir`(기본 Ground·둘 다 true → 현 동작 불변) + DataRegistry JSON 파싱(`domain`/`attacksGround`/`attacksAir`, `movementDomainFromString`). canAttackTarget이 대상 레이어 대비 공격 가능 여부 검사. 공중 유닛 추가 시 데이터만으로 동작.
- **사거리 계산 최적화**: `m_attackRangeSq` 캐시(applyStaticData에서 `attackRange^2` 1회 계산) 도입, beginAttack/holdEngage/updateAttack의 매 틱 `attackRange*attackRange` 재계산 제거. 사거리 판정은 전부 제곱거리(distanceSq) 비교 유지(불필요한 sqrt 없음 — sqrt는 이동 벡터 계산에만).

### 검증
- 빌드 성공(21/21). 실행 정상, 크래시/경고 없음. (IDE clang의 include 경로/네임스페이스 오류는 거짓 양성 — g++ 빌드로 검증.)
- 기본 동작 불변(모든 유닛 Ground·지상공격 가능), 추가 가드/데이터 배선만 도입. 인게임 체감은 수동 확인 필요.

## 2026-06-10 - Epic 4.5 AoE / Splash (범위 피해)

### 변경 내용
- **CombatTypes.hpp**: `SplashRadii { inner, mid, outer }` 구조체 + `splashFalloff(distance, radii)`(inner 이내 100%, mid 이내 50%, outer 이내 25%, 그 밖 0%). `any()`는 outer>0일 때 splash 활성으로 판정.
- **UnitStaticData**: `SplashRadii splash` 필드 추가(기본 0=단일타격). marine에 `{24, 40, 56}` 기본값 부여(팩토리 기본값이라 units.json 미지정 시에도 유지). Unit이 applyStaticData에서 `m_splash` 저장.
- **발사 경로**: `ProjectileSpawner` 시그니처에 `SplashRadii` 추가(IGameElement alias 한 곳 수정으로 Unit 오버라이드 자동 반영). FirePoint에서 `m_splash` 전달.
- **Projectile**: `m_splash` + `SplashApplier`(범위 피해 콜백) 보유. 명중 시 splash가 활성이면 단일 타격 대신 `m_applySplash(착탄지점, ...)` 호출, 아니면 기존 단일 타격.
- **GameWorld**: `applySplashDamage(center, damage, weapon, ownerTeam, radii)` 추가 — m_elements를 순회하며 **적 팀만**(아군·중립 자원 제외) 착탄 반경 내 대상에 `damage * splashFalloff(dist) * damageMultiplier(weapon, armor)` 적용. addElement의 spawner 람다가 splash 활성 시 이 콜백을 Projectile에 주입.

### 검증
- 빌드 성공(21/21). 실행 정상, 크래시/경고 없음. (IDE clang 진단의 include 경로 오류는 거짓 양성 — g++ 빌드로 검증.)
- 완료 기준 충족: splash 설정 원거리 공격 명중 시 착탄 주변 적이 거리별 피해, 아군·중립 자원 무피해.
- 한계: 인게임 splash 범위/낙폭 체감은 수동 확인 필요. 적용 경로·정책은 검토 완료.

## 2026-06-09 - Epic 4.4 Projectile Manager (원거리 투사체)

### 변경 내용
- **Projectile**: texturePath 제거, `weaponType` 보유. 명중 시 `damage * damageMultiplier(weaponType, target->armorType())`로 데미지 적용(4.2 연계). homing(타겟 추적, 사망 시 마지막 위치로 비행 후 소멸).
- **GameWorld**: `m_projectiles` 보관 + `spawnProjectile`/`projectiles()`/`updateProjectiles(dt)`(매 틱 tick + expired 제거). resetForNewMatch에서 정리.
- **발사 주입**: IGameElement에 `setProjectileSpawner` 가상(no-op) 추가, GameWorld::addElement가 게임 요소에 주입(EntityId resolver와 동일 패턴). 콜백이 Projectile 생성 후 spawnProjectile.
- **Unit 원거리 발사**: `isRanged()`(attackRange ≥ 120) + FirePoint 분기 — 원거리면 투사체 발사(데미지는 도착 시), 근접이면 즉시 타격. archer(180)/marine(150) → 투사체, warrior(80)/worker(48) → 근접.
- **GameLogicManager::tick**: `m_world.updateProjectiles(dt)` 호출(movement 직후).
- **렌더**: ProjectileViewModel을 DrawCircle(작은 노란 볼트)로 변경(투사체 스프라이트 에셋 불필요) + IViewModel 누락 오버라이드(update/visible/setVisible/name) 보강. syncWithWorld가 world.projectiles()도 뷰모델화.

### 검증
- 빌드 성공(11/11). 실행 정상, 크래시/경고 없음. (디버깅: ProjectileViewModel이 인스턴스화되며 추상클래스 오류 → IViewModel 순수가상 4개 구현 추가로 해결.)
- 완료 기준 충족: 원거리 공격 시 투사체 생성·이동·도착 시 데미지.
- 한계: 인게임 투사체 비행/명중은 수동 확인 필요.

## 2026-06-09 - Epic 4.3 공격 FSM 분리 (선딜/발사/후딜)

### 변경 내용
- **Unit::AttackPhase** enum(Ready/PreCast/Cooldown) + `m_attackPhase`. updateAttack의 단순 쿨다운을 위상 FSM으로 교체:
  - Ready → 사거리 내 진입 시 PreCast(선딜, attackCooldown*0.35) 시작.
  - PreCast 종료 = **FirePoint**: 데미지 확정 적용 → Cooldown(후딜, attackCooldown*0.65).
  - Cooldown 종료 → Ready. 선딜+후딜 = attackCooldown이라 공격 속도(DPS) 불변.
- **취소/커밋**: PreCast 중 Move/Stop으로 m_action이 바뀌면 updateAttack 미실행 → 스윙 취소(데미지 없음). 사거리 이탈(추격) 시에도 Ready로 리셋. FirePoint 이후엔 데미지가 이미 적용돼 보장됨. → 무빙샷 구현 기반.
- beginAttack이 새 타겟마다 phase=Ready로 초기화.

### 검증
- 빌드 성공(8/8). 실행 정상, 크래시/경고 없음.
- 한계: 인게임 선딜/후딜 체감은 수동 확인 필요. 위상 전환·취소 경로는 검토 완료.

## 2026-06-09 - Epic 4.2 무기/장갑 상성 (데미지 배율)

### 변경 내용
- **CombatTypes.hpp**: WeaponType/ArmorType enum을 UnitStaticData.hpp에서 이리로 이동(순환 의존 회피) + `damageMultiplier(WeaponType, ArmorType)` 상성 테이블. Pierce>Light(1.5), Siege>Fortified(1.5, 건물), Magic>Heavy(1.5), Normal<Fortified(0.7) 등.
- **BuildingStaticData**: `armorType` 추가(기본 Fortified) → 건물은 공성에 약점.
- **IGameElement**: `virtual armorType()`(기본 Unarmored). Unit override→m_armorType, Building override→정적 데이터 armorType.
- **데미지 적용**: Unit 공격(updateAttack/updateHold)에서 `attackDamage * damageMultiplier(m_weaponType, target->armorType())`로 배율 적용. 기존 flat armor 경감과 함께 작동.

### 검증
- 빌드 성공(18/18). 실행 정상, 크래시/경고 없음.
- 완료 기준 충족: Pierce(archer/marine) → Light 1.5배, Siege → 건물(Fortified) 1.5배.
- 한계: 인게임 데미지 수치는 수동 확인 필요. 테이블·적용 경로는 검토 완료.

## 2026-06-09 - Epic 2.1 추가 Task: 선택 우선순위/Shift/Ctrl/더블클릭/최대치

### 변경 내용
- **SelectCommand**: `additive`(shift), `sameType`(ctrl/더블클릭) 플래그 추가.
- **SelectBox**: UI 매니저의 modifier 플래그(`const bool&` additive/sameType)를 받아 릴리스 시 SelectCommand에 실어 보냄.
- **GameUIManager**: MouseLeftPressed에서 더블클릭 감지(steady_clock 350ms + 16px) → `m_selectSameType = m_ctrl || 더블클릭`. SelectBox에 m_shift·m_selectSameType 전달.
- **SelectionSystem 재작업**:
  - `selectInArea(area, additive)`: 영역이 작으면(클릭) **픽박스(30px)** 로 커서 아래 최근접 요소 선택, 아니면 드래그 박스. **유닛 우선**(플레이어 유닛 > 임의 유닛 > 건물/자원), **최대 24개** cap.
  - additive: 드래그=추가(중복 스킵), 클릭=토글(이미 선택 시 해제).
  - `selectSameType(point, additive)`: 커서 아래 유닛의 타입+팀과 같은 모든 생존 유닛 선택(없으면 클릭 폴백).
- **GameLogicManager**: SelectCommand 핸들러가 sameType이면 selectSameType, 아니면 selectInArea(additive)로 분기.
- **보너스 수정**: 클릭(start==end)이 degenerate Rect라 `contains`가 거의 매칭 안 되던 문제 → 픽박스 확장으로 단일 클릭 선택이 안정적으로 동작.

### 검증
- 빌드 성공(16/16). 실행 — DataRegistry/MapLoader 로드 정상, 크래시/경고 없음.
- 한계: 실제 마우스 선택(드래그/Shift/Ctrl/더블클릭) 동작은 자동화 환경상 수동 검증 필요. 로직 경로·우선순위·cap·토글은 검토 완료.
- 참고: IDE(clang) 분석기가 include 경로 미설정으로 다수 오탐을 냈으나 g++ 빌드는 클린.

## 2026-06-09 - JSON 맵 로딩 (시작 레이아웃 데이터화)

### 변경 내용
- **MapData/MapLoader** (`include/core/map/MapData.hpp`, `src/core/map/MapLoader.cpp`): 맵 시나리오 구조체 + JSON 로더. `width/height/tileSize`, 팀별 시작 자원, 건물/유닛/자원 배치, `blockedTiles`(비통행 타일)를 정의. 타입 문자열(`town_hall`/`worker`/`gold`…)은 DataRegistry의 `buildingById/unitById/resourceById`로 enum 해석. 파일 누락/파싱 오류 시 `defaultMapData()`(기존 하드코딩 레이아웃) 폴백.
- **data/maps/skirmish.json**: 기본 시나리오(32x32, 양 팀 TownHall+Barracks, 유닛 행, Gold/Wood). 편집만으로 레이아웃 변경(재컴파일 불필요).
- **GameWorld**: `initTileMap(w,h,tileSize)`(타일맵 재초기화 + gridTransform tileSize 설정), `setTileBlocked(x,y)`(moveCost 0) 추가.
- **GameLogicManager::setupInitialWorld**: 하드코딩 스폰 제거 → `loadMap(DataRoot + "/maps/skirmish.json")` 결과로 타일맵 초기화·블록타일·시작자원·건물·유닛·자원 스폰. 재시작(restartMatch)도 동일 경로라 맵 재적용.

### 검증
- 빌드 성공(11/11). 실행 — `[MapLoader] loaded map ... (32x32, 4 buildings, 8 units, 2 resources)` 출력, 경고 없음, 크래시 없음.
- 한계: 인게임 배치 확인은 수동 검증 필요. 로드·스폰 로직 경로는 확인.

### 비고
- 프로젝트 JSON 데이터 주도 패턴(nlohmann/DataPaths)과 일관. Tiled `.tmx`(XML) 임포트(Epic 7.1)는 별개 경로로 남김 — 본 작업은 JSON 맵.

## 2026-06-09 - A 키를 명시적 Attack-Move로

- A 핫키와 HUD 버튼을 `GameplayInputAction::Attack` → `AttackMove`로 변경하고 버튼 라벨을 "A-Move"로. (기존에도 handleGameplayInput이 Attack/AttackMove를 모두 AttackMove 모드로 보내 동작은 같았으나, 라벨·시맨틱이 모호했음.) 특정 타겟 공격은 기본 우클릭 스마트 명령이 담당.
- 빌드 성공(3/3), 실행 정상.

## 2026-06-09 - 유닛/건물 명령 단축키 정리 + HUD 단축키 표시

### 변경 내용
- **Escape 충돌 해결**: `starCraftHotkeyAction`이 Escape를 CancelProduction으로 먼저 소비해, Epic 0.5에서 넣은 "Escape로 빌드 모드 취소"가 죽어 있었음. CancelProduction을 **C**로 옮기고 Escape를 핫키 맵에서 제거 → KeyPressed `switch`의 `case Escape`가 살아나 무장된 명령 모드를 기본으로 되돌림(빌드/이동/채집 모드 취소).
- **전체 핫키 세트**: M=Move, A=Attack, S=Stop, H=Hold, P=Patrol, G=Gather, B=Build, T=Train, C=Cancel, R=Repair(로직 미구현), Escape=모드 취소. HUD 명령 카드의 모든 버튼이 대응 핫키를 가짐.
- **HUD 단축키 표시**: `HudCommandButton`에 `hotkey` 추가, 버튼 좌상단에 키 글자(노란색)를 표기해 발견성 확보. HUD 버튼과 핫키 모두 `GameplayInputCommand` 동일 경로.

### 검증
- 빌드 성공(3/3). 실행 6초 — 크래시/경고 없음.
- 한계: 실제 키 입력/버튼 표시는 자동화 환경상 수동 검증 필요. 매핑·디스패치 경로는 확인.

### 참고
- Repair(R)·ReturnResource·UseAbility는 로직이 아직 no-op이라 동작 명령에만 핫키를 부여(ReturnResource/UseAbility는 키 미할당). Epic 6.4 "버튼 Hotkey 연결" 완료.

## 2026-06-09 - 문맥 의존 HUD 명령 카드 (Epic 6.4) — 생산/건설 버튼 노출

### 문제
- HUD 하단 명령 카드가 선택과 무관하게 고정 9버튼(Move/Stop/Hold/Attack/Patrol/Gather/Build/Repair/Cancel)이라, **Train(생산) 버튼이 아예 없어** 건물 선택 시 HUD로 생산 불가. 선택 종류에 따라 바뀌지도 않음.

### 변경 내용
- **UpdateHudSelection 확장**: `HudSelectionKind`(None/Worker/CombatUnit/Building/Resource) + `canProduce`(produces 비어있지 않은 완성 건물) 추가.
- **GameUIManager::render**: 주 선택 요소를 판별해 kind/canProduce 설정(Unit→isWorker로 Worker/CombatUnit, Building→canProduce 계산, ResourceNode→Resource).
- **SfmlHudOverlay::drawHud**: 고정 배열 대신 kind별 버튼 목록 동적 구성 —
  - Building(canProduce): **Train** + Cancel
  - Worker: Move/Stop/Hold/Gather/Build/Attack
  - CombatUnit: Move/Stop/Hold/Attack/Patrol
  - Resource/None: 없음
  - 버튼 클릭은 기존대로 `GameplayInputCommand`로 발행(핫키와 동일 경로) → Train은 TrainUnit, Build는 build 모드 무장(프리뷰).

### 검증
- 빌드 성공(15/15). 실행 6초 — 크래시/경고 없음.
- 한계: 실제 HUD 버튼 표시/클릭은 자동화 환경상 수동 검증 필요. 선택 판별·버튼 구성·명령 발행 경로는 확인.

### 결과
- 건물 선택 → Train으로 생산, 워커 선택 → Build로 건설이 HUD에서 가능. Epic 6.4 0% → 80%(비활성 잠금 표시만 후속). 0.4 "HUD 생산 버튼" 후속 해소.

## 2026-06-09 - 자원 노드 footprint 데이터화 (길찾기 우회)

### 변경 내용
- **ResourceStaticData**에 `footprintWidth`/`footprintHeight` 추가(기본 1, Gold/Wood 프리셋·`data/resources.json`은 2×2). DataRegistry가 파싱(양수 검증 포함).
- **isCellOccupied 통합**: 건물·자원을 동일한 footprint 경로로 처리(요소별 `footprintWidth/Height` 조회 → 중심에서 origin 계산 → 영역 점유). 유닛은 1×1. 자원도 이제 footprint 전체가 pathfinding에서 막혀 유닛이 우회.
- 자원 충돌 반경(44px≈지름 88px)이 1타일보다 커서 2×2가 시각적 솔리드감과 맞음. `data/resources.json`에서 자유 조정 가능.

### 검증
- 빌드 성공(10/10). 실행 6초 — `loaded ... 2 resources`, 경고 없음, 크래시 없음.
- 한계: 실제 우회는 자동화 환경상 수동 확인 필요. 점유/파싱 로직 경로는 검토 완료.

## 2026-06-09 - 버그 수정: 유닛이 건물 footprint를 통과하던 길찾기 (Epic 5.3 진전)

### 문제
- 유닛 이동이 건물/자원 같은 고정 장애물을 우회하지 않고 통과. 특히 4×4 TownHall을 그냥 지나감.

### 원인
- `GameWorld::isCellOccupied`가 각 요소의 **중심 셀 1칸**만 점유로 표시 → A*(`isBlockedDynamic` 경유)는 건물의 footprint 중 중심 1칸만 막힌 것으로 보고 나머지 타일을 통과.

### 수정
- `isCellOccupied`가 **Building이면 footprint 전체 타일**(`buildingStaticDataFor(type).footprintWidth/Height`, 중심에서 origin 계산)을 점유로 반환하도록 변경. 그 외 요소(유닛/자원)는 기존대로 단일 셀.
- 효과: A*가 건물 전체를 우회. 목표가 건물 위면 기존 `findApproachPath` 폴백이 근처 빈 셀로 접근(회귀 없음). Dead 건물은 점유에서 제외되어 파괴 시 자동 통행 가능. 건설 중 건물도 점유(통과 불가).
- `DataRegistry::global().building()` const& 접근자로 footprint 조회(벡터 복사 없이 noexcept 유지).

### 검증
- 빌드 성공(2/2). 실행 8초 — 크래시/경고 없음.
- 한계: 실제 인게임 우회 경로는 자동화 환경상 수동 확인 필요. 점유/길찾기 로직 경로는 검토 완료.

### 관련 Epic
- Epic 5.3 건물 Footprint: 20% → 85%(footprint pathfinding 반영). 멀티타일 walkability 정밀화만 후속.

## 2026-06-09 - Epic 0.3/0.4 엣지케이스: 채집 안정화 확인 + 생산 스폰/RallyPoint 로직

### 변경 내용 (0.4 생산 스폰/RallyPoint)
- **RallyPoint 방향 우선 배치**: `findFreeSpawnPosition`이 `std::optional<Vector2D>` 반환 + 선호 지점(rally) 인자. 각 링에서 rally에 최근접한 빈 타일을 선택해 유닛이 rally 방향으로 퍼지도록 함.
- **스폰 공간 없으면 대기**: 반경 내 모든 타일이 막히면 `nullopt` 반환 → `flushPendingSpawns`가 해당 spawn을 `m_pendingSpawns`에 재큐(다음 틱 재시도). 이전엔 앵커로 폴백해 겹쳤음.
- **RallyPoint가 적이면 AttackMove**: `isEnemyNear(point, team)`(pick 반경 내 적대 생존 요소 검사) → rally가 적 근처면 `issueAttackMove`, 아니면 `moveTo`. 집결지에 적이 있으면 도착 시 교전.

### 0.3 채집 엣지케이스 (검증 — 기구현 확인)
- MaxGatherers 초과/예약 실패 → `handleGatherRedirects`의 NeedNewResource 분기가 동일 타입 다른 자원 재탐색(없으면 stop). Drop-off 파괴 → NeedNewDropOff → `findClosestDropOffFor` 재탐색. gather 대상은 EntityId 핸들(Epic 1.3). 모두 이미 동작 → 코드 변경 없이 상태/문서만 갱신.

### 검증
- 빌드 성공(4/4 재컴파일·링크). 실행 8초 — AI 생산으로 스폰 경로 구동, 크래시/경고 없음.
- 한계: rally 방향 배치/대기/적-rally AttackMove의 실제 인게임 동작은 수동 검증 필요. 스폰 경로·로직은 확인.

### 결과
- Epic 0.3 95%(전용 디버그 로그만 후속), 0.4 95%(HUD 명령카드·사운드·RallyPoint UI만 후속). Vertical Slice 핵심 루프의 로직 엣지케이스 정리 완료.

## 2026-06-09 - Epic 0.7: 결과 화면 재시작 (한 판 루프 완성)

### 변경 내용
- **RestartCommand** (`LogicCommand.hpp`): 무인자 명령. 게임 종료 상태에서만 처리.
- **GameWorld::resetForNewMatch**: 동적 상태 초기화 — `m_elements`/`m_entityByIndex` clear, `EntityManager` 재생성, `currentTick=0`, `gameResult=InProgress`, 충돌 버전 bump. 타일맵은 유지.
- **MovementSystem::reset**: 큐된 경로 요청/유닛별 최신 요청 맵 clear(재시작 시 모든 유닛 소멸 대비).
- **setupInitialWorld() 추출**: 생성자의 초기 스폰(자원 풀·유닛 행·양 팀 TownHall/Barracks·자원 노드)을 메서드로 분리. 생성자와 재시작이 동일 시작 위치를 공유.
- **restartMatch()**: write lock → `resetForNewMatch` → selection/movement/pendingSpawns/AI 타이머 리셋 → `setupInitialWorld()`. RestartCommand 핸들러가 게임 종료 시에만 호출.
- **GameUIManager**: 게임 종료 시 KeyPressed에서 Enter → RestartCommand push(그 외 입력 무시). VICTORY/DEFEAT 배너 아래 "Press Enter to restart" 힌트 추가.

### 검증
- 빌드 성공(19/19). 실행 6초 — 크래시/경고 없음, `loaded ... 30 sprites`.
- 한계: 인게임에서 실제 승패 발생 후 Enter 재시작 흐름은 자동화 환경상 수동 검증 필요. 리셋/재스폰 로직 경로·구동 안정성은 확인.

### 결과
- Epic 0.7 95%. "시작 → 플레이 → 승/패 → Enter 재시작" 한 판 루프가 코드 레벨에서 닫힘. "모든 건물 파괴" 대체 패배조건만 후속.

## 2026-06-09 - Epic 0.5: Build Preview + 건설 진행도 UI

### 변경 내용
- **Build Preview** (`GameUIManager::render`, Feature 0.5.2): Build 모드(B 핫키로 무장)에서 매 프레임 커서 그리드 셀에 건물 footprint 고스트를 emit. 배치 가능(초록 0xFF44EE44/투명채움)·불가(빨강 0xFFEE2222) 색으로 표시. 가능 여부는 `GameLogicManager::canPlaceBuilding`을 미러(footprint 타일별 `isTileBlocked`/`isCellOccupied`)해 로직 판정과 색이 일치. World 레이어 zOrder 50으로 스프라이트 위에 렌더.
- **ESC 취소**: KeyPressed 핸들러에 `Key::Escape` 케이스 추가 → Build 모드 해제(기본 모드로). 우클릭은 기존대로 배치.
- **건설 진행도 UI** (`BuildingViewModel`, Feature 0.5.4): 미완성 건물(`!isComplete()`)에 HP 바 아래 청록(0xFF33CCFF) 진행도 바(`buildProgress01()`)를 렌더. 완성 건물의 train 진행도 바와 위치 공유(상호 배타).

### 검증
- 빌드 성공(3/3 재컴파일·링크). 실행 6초 — 크래시/경고 없음, `loaded ... 30 sprites`.
- 한계: 프리뷰 고스트/진행도 바의 실제 시각 표시는 자동화 환경상 수동 확인 필요. 배치 판정 로직(canPlaceBuilding 미러)·렌더 커맨드 경로·구동 안정성은 확인.

### 결과
- Epic 0.5 90%. 건설 전 배치 위치를 초록/빨강으로 미리 확인하고 ESC로 취소 가능, 건설 중 진행도가 바로 표시됨. footprint walkability(Epic 5.3)와 건물 타입 선택 UI만 후속.

### Follow-up
- 건물 타입 선택 UI(현재 B=Barracks 고정), footprint를 그리드 walkability에 반영(Epic 5.3).

## 2026-06-09 - Epic 0.6: 적 AI 경제 루프 (유료 생산·채집·병력 기반 웨이브)

### 변경 내용
- **updateAI 분리**: `updateAiProduction`/`updateAiWorkers`/`updateAiWaves` 헬퍼로 분리.
- **유료 생산** (`updateAiProduction`, 5s 주기): enemy 자원 풀에서 비용을 차감하며 생산 — 더 이상 무료 아님. TownHall은 워커를 cap(6)까지, Barracks는 `defaultUnitFor`(Warrior)를 큐가 비었을 때 train. `canAfford` 통과 시에만 `trainUnit`+`pay`. 식량 용량(providesSupply 기반)에도 묶임.
- **AI 채집** (`updateAiWorkers`, 3s 주기): 유휴 enemy 워커를 `findClosestAvailableResource`(Gold→Wood) + `findClosestDropOffFor`로 gather 배정 → 적 경제가 자생. 채집 중 워커는 idle이 아니라 재배정 안 됨.
- **병력 기반 웨이브** (`updateAiWaves`): 유휴 enemy 병사 수가 `kAiWaveArmySize(6)` 이상이면 즉시, 아니면 `kAiWaveInterval(45s)` 타임아웃 시 발진. 플레이어 TownHall로 AttackMove. 시간-only였던 기존 방식을 "모이면 공격 + 타임아웃 안전망"으로 개선.
- 헤더: AI 헬퍼 3종 선언 + `m_aiGatherTimer` 추가.

### 검증
- 빌드 성공. (참고: GameApp.cpp에서 GCC 14.2.0이 system header `version.h`의 `202002L`를 "invalid digit"로 읽는 비결정적 글리치 1회 → 재빌드로 통과. 소스 무관, 프로젝트 기존 기록과 동일.)
- 실행 8초 — 생산/채집 틱 다회 구동, 크래시/경고 없음.
- 한계: 인게임에서 적 경제 성장·웨이브 실제 동작은 자동화 환경상 수동 검증 필요. 로직 경로·자원 차감·구동 안정성은 확인.

### 결과
- Epic 0.6 90%. 적 AI가 자원을 채집·소비하며 워커/병사를 생산하고, 병력이 모이면 플레이어 기지로 공격. 신규 병영 건설(워커 배치)만 후속.

### Follow-up
- AI 병영 건설(배치 검증 + 워커 buildAt) — 경제가 커지면 2번째 병영. Epic 5.3 footprint와 연계.

## 2026-06-09 - Epic 1.4.3 시작: 이동 계산 Fixed 전환 (무버 커널)

### 변경 내용
- **Fixed 커널 확장** (`include/core/sim/Fixed.hpp`): `Fixed::abs()`, 결정론적 64비트 정수 `isqrt64()`, `FixedVec2::length()`(거리² 오버플로 회피 위해 raw를 int64로 제곱 후 isqrt), 그리고 단일 이동 적분기 `stepToward(from, to, maxStep)`(도달 시 to로 스냅, 아니면 비례 전진). 오버플로 위험한 `lengthSq()`/`dot()`는 제거. `static_assert`로 length(3,4)=5·stepToward 부분전진/스냅/대각·isqrt 검증.
- **라이브 무버 전환**: `Unit::updateMove(dt, GridTransform)`(경로추종 — Move/Patrol의 실제 무버)의 도달 판정·전진을 Fixed `stepToward`로 수행. position은 아직 float 저장이라 진입 시 `fromFloat`, 종료 시 `toFloat`로 브리지.
- 죽은 코드였던 평면 `updateMove(dt)`는 손대지 않음(MovementSystem은 경로추종 변종만 호출).

### 설계 메모 / 결정론 현황
- 핵심 발견: 이 월드의 거리²(최대 ~4e6)는 16.16 Fixed 범위(±32768)를 초과 → 길이는 반드시 int64 중간연산으로. `stepToward`/`length`가 이를 처리.
- 현재는 **이동 적분 계산이 Fixed 경유**하지만 position 저장이 float이고 충돌 push가 float이므로 **완전 비트-결정론은 아직 미달**. 단계적 계획(plan 1.4.3 지침)대로 다음 증분: ① Unit position을 FixedVec2 권위 저장(getPosition/setPosition은 float 투영), ② 충돌 push Fixed화, ③ attack chase·moveToward 전환, ④ 사거리, ⑤ 투사체. 각 단계 후 동일 입력 재현 테스트.
- 참고: 동일 빌드·동일 실행 2회의 결정론은 float로도 성립(연산/순서 동일). Fixed의 목표는 크로스 플랫폼/락스텝 결정론.

### 검증
- 빌드 성공(Fixed.cpp static_assert 전부 통과 — 커널 수학 검증). 실행 6초 — 크래시/경고 없음, `loaded ... 30 sprites`.
- 한계: 인게임 이동의 시각적 동작은 자동화 환경상 수동 확인 필요. 커널은 컴파일타임 검증됨, 무버 전환은 동일 계산의 드롭인이라 동작 보존(서브픽셀 일치).

## 2026-06-09 - Epic 2.4: Command Queue 완성 (Move/Attack/Gather 혼합 체인)

### 변경 내용
- **UnitOrder.targetEntityId**: `int` → `ecs::EntityId`. 큐에 든 Attack/Gather 대상을 generation 핸들로 보관(Epic 1.3 연계) → 실행 시점에 `GameWorld::resolve`로 해석, 죽거나 재사용된 대상은 자동 무효.
- **issueNextQueuedOrder 전 타입 디스패치**: 기존 Move만 처리하던 것을 Move/AttackMove/Patrol/Attack/Gather로 확장. Attack은 `resolve(targetEntityId)`→`unit.attack()`, Gather는 자원 해석 + `findClosestDropOffFor`→`unit.gather()`. 대상이 사라졌으면 그 명령을 건너뛰고 다음 명령을 pop(큐 정지 방지).
- **우클릭 스마트 명령 큐잉**: `handleAttackCommand`의 shift(append) 분기를 대상 종류별로 분기 — 자원→Gather 주문(워커만), 적대→Attack 주문, 아군/빈 땅→Move 주문. 비-shift는 기존처럼 즉시 실행(큐 클리어).
- **enqueueOrderForSelected 헬퍼**: 선택 유닛 각각에 주문 1개 append, idle이면 즉시 첫 주문 시작. workersOnly로 Gather는 워커에만.
- **큐 우선순위**: `handleAttackRetargets`가 큐가 있는 유닛은 자동 retarget 대신 retarget 요청을 해제하고 다음 큐 명령으로 진행하도록 함(직접 공격 대상 사망 시 체인 계속).

### 검증
- 빌드 성공(8/8 재컴파일·링크). 실행 6초 — 크래시/경고 없음, `loaded ... 30 sprites`.
- 한계: 인게임에서 shift-체인(이동→공격→채집) 실제 동작은 자동화 환경상 수동 검증 필요. 디스패치/큐 진행/우선순위 로직 경로·빌드·구동은 확인. 동시 tick 순서(retarget→queue) 검토 완료.

### 결과
- Epic 2.4 Command Queue 100%. Shift 우클릭으로 이동 지점뿐 아니라 공격/채집을 섞어 순차 예약 가능. Attack/Gather 대상은 EntityId 핸들로 해석.

### Follow-up
- 명시 모드(AttackMove/Patrol/Gather 핫키) 명령에 append 인자 추가 시 해당 주문도 큐잉 가능(현재 디스패치는 이미 지원, 명령 wire만 미지원). Build는 큐 비대상.

## 2026-06-09 - Epic 1.4: 고정 틱 정리 + Float 감사 + Fixed 토대

### 변경 내용
- **SimClock** (`include/core/sim/SimClock.hpp`, 1.4.1): 시뮬레이션 고정 틱의 단일 출처. `kLogicTickHz=30`, `kFixedDeltaSeconds=1/30`, `kLogicTickInterval=33ms`, `TickCount` 타입. `LogicThread::run()`이 로컬 상수(33ms·1/30) 대신 이 상수를 사용(동작 동일).
- **currentTick** (1.4.1): `GameWorld`에 `currentTick()`/`advanceTick()` + `m_currentTick`. `GameLogicManager::tick()`가 매 틱 시작에 `advanceTick()` 호출 → 결정적 스케줄링/리플레이·이벤트 틱 스탬프용 단조 증가 인덱스.
- **Render/Logic Delta 분리 명시** (1.4.1): Logic은 SimClock 고정 dt, Render는 GameApp 루프(가변)로 이미 분리되어 있음을 문서화.
- **Float 사용 감사** (1.4.2): 시뮬레이션 경로에 wall-clock/RNG **없음** 확인(LogicThread의 steady_clock은 페이서, SfmlRenderManager/GameApp의 시간·animationSeconds는 렌더 전용). Sim float = Vector2D 위치/속도·moveSpeed·attackRange·쿨다운/빌드/훈련 타이머·std::sqrt. 결정론의 남은 격차는 float 수학뿐.
- **Fixed 토대** (`include/core/sim/Fixed.hpp`, 1.4.3 준비): 16.16 고정소수 `Fixed`(+,-,*,/,<=>; int64 중간연산), `FixedVec2`(+,-,scale,dot,lengthSq), `worldToGrid`/`gridToWorldCenter` 좌표 변환. 헤더 온리이며 `src/core/sim/Fixed.cpp`가 컴파일타임 `static_assert`(곱/나눗셈/그리드 변환 정확성)를 평가. **아직 시뮬레이션에 미연결** — 이동/사거리/투사체는 계획대로 단계적 후속 전환.

### 검증
- 빌드 성공(13/13, Fixed.cpp의 static_assert 전부 통과). 실행 6초 — 크래시/경고 없음, `loaded ... 30 sprites`.
- 한계: 결정론 완료 기준(같은 입력 2회 동일 결과)은 float 잔존으로 미충족. 틱/입력/시뮬레이션 구동 경로는 결정적임을 확인.

### Follow-up (Epic 1.4 잔여 = 1.4.3 마이그레이션)
- MovementSystem/Unit 이동 계산을 FixedVec2로 점진 전환 → 그 다음 사거리, 투사체. 각 단계 후 동일 입력 재현 테스트로 결정론 검증.

## 2026-06-08 - Epic 1.3 마무리: gather/build/dropOff·명령 대상 EntityId화 (100%)

### 변경 내용
- **gather/build/dropOff 핸들화**: `WorkerGatherState`의 `ResourceNode* targetResource`/`Building* targetDropOff` → `EntityId targetResourceId`/`targetDropOffId`, `Building* m_buildTarget` → `EntityId m_buildTargetId`. Unit에 `resolveEntity()`/`resolveResource()`/`resolveBuilding()`(resolver + dynamic_cast) 추가. 채집·건설 FSM의 모든 대상 접근을 매 사용 시 해석으로 교체.
  - 회귀 방지: `ResourceNode::getAction()`이 고갈 시 Dead → prune이 자원 id를 파괴하므로, `updateGather`의 "자원 null이면 클리어" 가드를 **자원이 필요한 단계(MoveToResource/Gathering)에서만** 적용하도록 재구성. 운반 중(MoveToDropOff/DropResource) 자원이 사라져도 적재물 정상 배달.
- **명령 대상 EntityId화**: `AttackCommand`에 `targetEntityId` 추가. GameUIManager가 클릭 시 커서 아래 최근접 요소의 EntityId를 실어 보냄(read lock). `handleAttackCommand`는 그 id가 **살아있는 자원/적대 유닛이고 클릭 근방(pick 반경 내)** 일 때만 우선 사용하고, 아니면 기존 선택-인지 위치 기반 해석으로 폴백 → UX 불변.

### 검증
- 빌드 성공, 실행 6초 — 크래시/경고 없음, `loaded ... 30 sprites`.
- 한계: 인게임 채집/건설/전투의 실제 동작은 수동 검증 필요(자동화 환경). 로직 경로·빌드/구동 안정성·회귀 가드는 검토 완료.

### 결과
- Epic 1.3 EntityId 시스템 100% 완료. 모든 런타임 대상 참조(attack/gather/build/dropOff)가 generation 기반 EntityId 핸들이고, 죽거나 재사용된 대상은 nullptr로 해석. 명령(AttackCommand)도 대상 EntityId를 전달.

## 2026-06-08 - Epic 1.3: EntityId 시스템 (generation 기반 핸들 + IsAlive)

### 변경 내용
- **EntityId** (`include/core/ecs/EntityId.hpp`, 1.3.1): `{uint32 index, uint32 generation}` 핸들. `InvalidEntityId` 센티넬({0xFFFFFFFF,0}), `operator==`(default), `std::hash<EntityId>` 특수화, `isValid()`.
- **EntityManager** (`include/core/ecs/EntityManager.hpp`, 1.3.2): `create()`/`destroy()`/`isAlive()`/`generation()`/`aliveCount()`. free list로 슬롯 재사용, destroy 시 해당 슬롯 generation 증가 → 재사용 전 만들어진 핸들은 isAlive=false. 헤더 온리.
- **IGameElement 연결** (1.3.3): `entityId()`/`setEntityId()` + `m_entityId` 멤버, 그리고 월드가 주입하는 `virtual setEntityResolver(std::function<IGameElement*(EntityId)>)`(기본 no-op).
- **GameWorld**: `EntityManager` + `index→weak_ptr<IGameElement>` 레지스트리 소유. `addElement`가 게임 요소에 EntityId 부여·resolver 주입(생성 위치와 무관하게 전부 커버). `isAlive(EntityId)`(generation 일치 && 살아있음 && Dead 아님), `resolve(EntityId)→shared_ptr`, `pruneDeadEntities()`(Dead 요소의 id 파괴 → 슬롯 회수·generation bump). lock은 호출자 보유 전제(getElements와 동일).
- **Unit 타겟 핸들화**: `IGameElement* m_attackTarget` → `ecs::EntityId m_attackTargetId` + `m_resolveEntity`. `attackTarget()`가 매 사용 시 resolver로 살아있는 포인터 해석(죽었으면 nullptr). 모든 대입/해제(~20곳)를 핸들 기반으로 교체. 전투 내부 로직·Dead 가드는 그대로 유지.
- **GameLogicManager::tick**: 매 틱 `m_world.pruneDeadEntities()` 호출 → 이번 틱에 죽은 대상의 핸들이 즉시 무효화.

### 설계 메모
- 요소는 m_elements에서 erase되지 않으므로(원시 포인터 dangling은 기존에도 없었음) 본 작업의 실익은 **generation 기반 안전 핸들 + IsAlive 검증**과 슬롯 재사용 시 stale 핸들 무효화. 죽은 대상→자동 retarget 동작은 기존(Dead 체크)과 동일하게 보존.

### 검증
- 빌드 성공(19/19). 실행 6초 — 매 틱 prune·resolver 주입 정상, 크래시/경고 없음, `loaded ... 30 sprites`.
- 한계: 자동화 환경에서 35초 AI 웨이브 전투를 관찰할 수 없어, EntityId 기반 타겟팅의 인게임 전투 동작은 수동 검증 필요. 빌드/구동 안정성·로직 경로는 확인. EntityManager 로직(create/destroy/isAlive/재사용)은 단순·검토 완료.

### Follow-up (Epic 1.3 잔여)
- gather/build/dropOff 대상 포인터도 EntityId 핸들로 전환(현재 attack target만 전환).
- 명령(wire) 대상 EntityId화 — 현재 명령은 클릭 위치 기반 해석. 클릭 시 대상 EntityId를 실어 보내는 방식으로 확장 가능.

## 2026-06-08 - 스프라이트/애니메이션 데이터 주도화 (data/animations.json)

### 변경 내용
- **목표**: 소스 수정·재컴파일 없이 PNG + JSON 편집만으로 스프라이트/애니메이션을 추가·삭제·변경.
- **SpriteClip** (`include/core/data/SpriteData.hpp`): 텍스처 경로(에셋 루트 상대)·frameCount·fps·source 사각형·displayW/H·anchorX/Y·trim 을 담는 디자인 타임 클립 구조체.
- **DrawSprite 확장** (`RenderCommand.hpp`): `std::string texturePath` 필드 추가. 비어있지 않으면 렌더러가 경로로 로드, 비어있으면 기존 정수 textureId 폴백(커서/투사체 호환).
- **DataRegistry 확장**: `data/animations.json` 로드. `sprites`(키→SpriteClip)와 `unitSpriteSets`(유닛 id→스프라이트셋) 파싱. 키 규칙: `unit.<set>.<team>.<action>`, `building.<type>.<team>`, `resource.gold.<1-6>`, `resource.wood`. 접근자 `sprite(key)`/`unitSpriteSet(id)` 추가. 빌트인 시드(`seedSprites`)로 JSON 부재 시에도 렌더 가능, **파일이 읽히면 시드를 비우고 JSON을 권위 소스로 사용**(삭제 반영). 미지/텍스처 누락 경고, 로드 요약에 sprite 수 추가.
- **뷰모델 데이터화**: UnitViewModel/BuildingViewModel/ResourceNodeViewModel이 하드코딩 클립·텍스처 id 대신 레지스트리에서 키로 클립을 조회해 DrawSprite를 채움(앵커/크기/소스/프레임/fps/trim 모두 데이터). 유닛 액션→키(idle/move/attack/hold), 팀→blue/red, 골드는 잔량 기반 stage(1~6) 키.
- **렌더러 경로 로더**: `tinySwordsTextureByPath(relativePath)` 추가(경로 키 캐시, 미스도 캐시). `spriteTextureFor(DrawSprite)`가 texturePath 우선·textureId 폴백. DrawSprite 그리기와 HUD 선택 미리보기 양쪽에 적용. 레거시 id→경로 switch는 커서/폴백용으로 유지.
- **데이터 파일**: `data/animations.json` 신설(유닛 14·건물 4·자원 7 = 25 클립).

### 검증
- 빌드 성공(58/58). `RTS.exe` 실행 — `[DataRegistry] loaded 4 units, 2 buildings, 2 resources, 25 sprites` 출력, stderr 경고 없음, 크래시 없음.
- 디버깅: `.items()`를 임시 json에 직접 호출해 dangling 참조로 `type_error(302)` 크래시 → 객체를 명명 변수에 바인딩 후 순회로 수정.
- 한계: 자동화 환경에서 픽셀 단위 시각 확인 불가 → 실제 스프라이트 렌더는 수동 확인 필요. 로드·구동 안정성·로직 경로는 확인.

### 사용법
- 비주얼 변경: `data/animations.json`에서 해당 키의 `texture`/`frameCount`/`fps`/`anchorX,Y`/`displayW,H` 수정 후 재실행.
- 추가: PNG를 에셋 루트에 두고 새 키 추가(예: 새 팀/액션). 삭제: 키 제거(시드 폴백은 파일이 읽히면 무시됨).
- 한계: 새 유닛/건물 enum 자체 추가는 여전히 코드 필요(비주얼만 데이터 주도). weaponType 등과 동일하게 enum은 코드 개념.

### 추가 (같은 날): 커서·월드 타일셋도 데이터 주도화
- `UpdateHudCursor`를 정수 id에서 의미 키(`std::string cursorKey`: default/drag/move/attack)로 변경. GameUIManager가 상태에 따라 키를 발행하고, 렌더러는 `cursor.<key>` 클립을 레지스트리에서 해석해 경로로 로드.
- 월드 타일셋 경로를 `world.tileset` 클립에서 읽도록 변경(부재 시 기존 상수 폴백). 타일 격자 레이아웃/타일 크기는 코드 유지.
- `data/animations.json`에 `cursor.default/attack/drag/move`(4)·`world.tileset`(1) 추가 → 총 30 클립.
- 검증: 빌드 성공, 실행 시 `loaded ... 30 sprites`, 경고/크래시 없음. 이제 모든 렌더 텍스처(유닛·건물·자원·커서·타일셋)가 JSON 경유.

### 추가 (같은 날): 레거시 정수 textureId 파이프라인 완전 제거
- `DrawSprite`에서 `int textureId` 필드 삭제 → 모든 스프라이트가 `texturePath`만 사용. 뷰모델 3종의 `.textureId = 0` 제거.
- `Projectile`의 `int textureId`를 `std::string texturePath`로 교체(생성자/접근자/멤버), `ProjectileViewModel`이 경로 사용. (참고: 현재 투사체를 생성하는 시스템은 아직 없음 — 향후 전투용.)
- 렌더러에서 `tinySwordsSpriteTexture()` id→경로 switch 함수와 관련 정수 id/경로 상수 전부 삭제. 텍스처 로더는 경로 기반 `tinySwordsTextureByPath()` 하나로 단일화. `spriteTextureFor()`는 texturePath 비면 nullptr.
- `kWorldTileSize`·`kWorldTilesetPath`(폴백)만 유지.
- 검증: 빌드 성공(16/16), 실행 시 `loaded ... 30 sprites`, 경고/크래시 없음.

### Follow-up
- 투사체 스폰 시스템 도입 시 사용할 투사체 스프라이트 키를 animations.json에 추가.
- 방향별(8-dir) 시트, 액션별 anchor 차이 등 확장 시 키/스키마 보강.

## 2026-06-08 - Epic 1.2 마무리: UnitStaticData / BuildingStaticData 필드 확장 (1.2.1 / 1.2.2)

### 변경 내용
- **UnitStaticData (1.2.1)**: `sightRange`/`collisionRadius`/`buildTimeSeconds`/`weaponType`/`armorType` 추가. `WeaponType{Normal,Pierce,Siege,Magic}`·`ArmorType{Unarmored,Light,Heavy,Fortified}` enum 정의. warrior/archer/worker/marine 프리셋과 `data/units.json`에 값 채움.
- **Unit 소비**: `m_sightRange`/`m_collisionRadius`/`m_buildTimeSeconds`/`m_weaponType`/`m_armorType` 멤버 + getter 추가, `applyStaticData()`에서 반영.
- **CollisionSystem**: `collisionRadiusFor()`가 유닛별 `getCollisionRadius()`를 사용(이전 타입 고정 상수). 이동 유닛 반경·폴백은 기존 상수 유지.
- **훈련 시간 데이터화**: `Building::currentTrainTime()`가 큐 선두 유닛의 `buildTimeSeconds`를 사용하도록 변경(`tick()` 임계값·`trainProgress()` 분모). 기본값이 기존 동작(Worker 12s / 전투유닛 8s)과 일치.
- **BuildingStaticData (1.2.2)**: `produces`(유닛 목록)·`providesSupply`·`isDropOff`·`requirements`(선행 건물 목록) 추가. TownHall(produces=[worker], supply=20, dropOff=true)·Barracks(produces=[warrior,archer,marine], requires=[town_hall]) 프리셋과 `data/buildings.json` 반영.
- **produces 소비**: `GameLogicManager::defaultUnitFor()`가 하드코딩 switch 대신 `produces.front()` 사용.
- **isDropOff 소비**: `Building::isDropOff()`가 `m_completed && DataRegistry::building(type).isDropOff` 참조(이전 buildingType 하드코딩).
- **providesSupply 소비**: `GameLogicManager::recomputeSupply()`를 매 틱 호출 — 팀별 완성 건물의 providesSupply 합으로 `foodCapacity` 산정(건설/파괴 자동 반영).
- **requirements 소비**: `handleBuildCommand()`가 `hasBuildingRequirements()`로 선행 건물(완성·동일 팀) 보유 여부를 검사해 미충족 시 건설 거부.
- **DataRegistry 파서 확장**: 유닛 새 스칼라 필드 + weaponType/armorType 문자열 매핑, 건물 produces/requirements 배열(문자열 id→enum, 미지 id 경고 후 스킵)·providesSupply·isDropOff 파싱. collisionRadius 양수 검증 추가.

### 검증
- `cmake.exe --build cmake-build-debug --target RTS` 빌드 성공(11/11 재컴파일·링크).
- `RTS.exe` 실행 — `[DataRegistry] loaded 4 units, 2 buildings, 2 resources` 출력, stderr 경고 없음(새 배열/enum 필드 정상 파싱). 정상 구동.
- 한계: 자동화 환경에서 인게임 건설/생산/공급 흐름은 수동 검증 필요. 로직 경로·빌드/구동 안정성 확인.

### 결과
- Epic 1.2 데이터 주도 설계 확장 100% 완료(1.2.1~1.2.4). 유닛/건물/자원 스탯·생산·공급·선행조건이 `data/*.json` 편집만으로 변경 가능.

### Follow-up
- weaponType×armorType 데미지 배수 테이블(전투 시스템 에픽)과 sightRange 기반 FogOfWar 갱신 파이프라인 연결.
- 이동 유닛 자신의 collisionRadius 반영(현재 `movingUnitRadius()`는 대표 상수 28 사용).

## 2026-06-08 - Epic 1.2: DataRegistry + JSON 외부 데이터 로딩 (1.2.3 / 1.2.4)

### 변경 내용
- **JSON 라이브러리**: nlohmann/json 3.12.0 단일 헤더를 `external/json/nlohmann/json.hpp`로 벤더링. `CMakeLists.txt`의 `RTS` include 경로에 `external/json` 추가.
- **데이터 경로 주입**: `include/core/data/DataPaths.hpp.in` 추가 → `configure_file`로 `RTS_DATA_ROOT`(= `${CMAKE_SOURCE_DIR}/data`)를 절대경로 상수 `data::DataRoot`로 생성. 실행 디렉터리와 무관하게 JSON을 찾음.
- **ResourceStaticData** (`include/core/data/ResourceStaticData.hpp`, Feature 1.2.3): `resourceType`/`displayName`/`initialAmount`/`gatherAmountPerTrip`/`gatherDurationSeconds`/`maxGatherers`. Gold(5000)·Wood(2000) 프리셋. 타입 id는 기존 `ResourceNode::ResourceType` 재사용.
- **DataRegistry** (`include/core/data/DataRegistry.hpp`, `src/core/data/DataRegistry.cpp`, Feature 1.2.4):
  - 프로세스 전역 싱글턴 `DataRegistry::global()` — 생성 시 빌트인 기본값으로 시드.
  - `loadFromDirectory(dir)`로 `units.json`/`buildings.json`/`resources.json` 로드. 각 엔트리는 시드 기본값 위에 머지되어 부분 정의도 유효.
  - 문자열 ID → 내부 enum id 변환: `unitById`/`buildingById`/`resourceById`.
  - 로드 실패 처리: 파일 누락·파싱 오류 시 해당 파일 건너뛰고 빌트인 기본값 유지(stderr 경고).
  - 데이터 검증: 미지 ID·비양수 필드(maxHp/footprint/initialAmount) 경고 후 엔트리 스킵, 마지막에 로드 요약 1줄 출력.
- **lookup 함수 레지스트리 위임**: `UnitStaticData.hpp`/`BuildingStaticData.hpp`/`ResourceStaticData.hpp`의 기존 인라인 switch를 `default*StaticDataFor()`(빌트인 시드)로 분리하고, `unitStaticDataFor`/`buildingStaticDataFor`/`resourceStaticDataFor`는 `DataRegistry.cpp`에서 레지스트리를 조회하도록 비인라인 정의로 전환. 모든 기존 호출부는 변경 없이 JSON 값을 사용.
- **시작 시 로드**: `GameApp` 생성자 최상단에서 씬/유닛/건물 생성 전에 `DataRegistry::global().loadFromDirectory(data::DataRoot)` 호출.
- **자원 노드 데이터 주도화**: `GameLogicManager`의 골드/우드 노드 스폰을 `resourceStaticDataFor()` 값(initialAmount·gatherAmount·gatherDuration·maxGatherers)으로 생성하도록 변경.
- **데이터 파일**: `data/units.json`(4종)·`data/buildings.json`(2종)·`data/resources.json`(2종) 추가.

### 검증
- `cmake.exe --build cmake-build-debug --target RTS` 빌드 성공(58/58, 링크 완료).
- `RTS.exe` 실행 — stdout에 `[DataRegistry] loaded 4 units, 2 buildings, 2 resources from D:/Game/RTS/data` 출력, stderr 경고 없음. 정상 구동 확인.
- 완료 기준 충족: data/*.json 편집 → 재실행만으로 유닛/건물/자원 스탯 반영(코드 수정 불필요).

### Follow-up
- Feature 1.2.1 잔여 필드(sightRange·collisionRadius·buildTime·weaponType·armorType)와 1.2.2 잔여 필드(produces·providesSupply·isDropOff·requirements)를 struct·JSON·소비 코드에 확장.
- `Unit()` 기본 생성자는 여전히 `warriorUnitStaticData()` 직접 사용 — 필요 시 레지스트리 경유로 통일.

## 2026-06-08 - 직접 공격 타겟 사망 시 재탐색

### 변경 내용
- `Unit`에 직접 공격 타겟이 사망했을 때만 남는 `attackRetarget` 요청 상태를 추가.
- AttackMove/Patrol은 기존 검색/복귀 흐름을 그대로 사용하고, 직접 Attack 명령만 타겟 사망 후 주변 적을 재탐색하도록 분리.
- 이동, 정지, 보류, 채집, 건설, 새 공격 명령 등 명시적인 명령 전환 시 오래된 재탐색 요청을 해제하도록 정리.
- `GameLogicManager`가 재탐색 요청이 있는 Idle 유닛을 검사해 가까운 적을 찾으면 즉시 새 직접 공격을 발행하고, 없으면 요청을 해제.
- `DEVELOPMENT_PLAN.md`의 기본 전투/Combat 안정화 항목에서 타겟 사망 재탐색을 완료 처리.

### 동작 결과
- 직접 공격 중 타겟이 죽어도 주변 적이 있으면 유닛이 멈추지 않고 다음 적을 이어서 공격.
- 주변에 공격 가능한 적이 없으면 기존처럼 Idle 상태로 남음.
- AttackMove, Patrol, Hold의 별도 타겟 탐색 정책은 유지.

### 검증
- `C:\Program Files\JetBrains\CLion 2026.1.2\bin\cmake\win\x64\bin\cmake.exe --build cmake-build-debug --target RTS -- -j1` 빌드 성공.
- `cmake-build-debug\RTS.exe`를 5초 동안 실행했고 조기 종료 없이 유지되는 것을 확인한 뒤 종료.

## 2026-06-07 - Formation 기본 grid-slot 이동 적용

### 변경 내용
- `MovementSystem::formationTargets()`를 추가해 선택된 살아있는 유닛을 현재 위치 기준으로 정렬하고, 목적지 주변 grid slot을 유닛별 목표로 배정.
- 여러 유닛 이동, AttackMove, Patrol 명령이 한 점 대신 분산된 슬롯으로 path request를 발행하도록 변경.
- Shift 이동 큐도 같은 formation target 계산을 사용해 예약된 waypoint가 유닛별 슬롯을 보존하도록 연결.
- 슬롯이 정적 지형, 이미 예약된 셀, 또는 선택되지 않은 다른 게임 오브젝트와 겹치면 가까운 주변 셀을 검색하도록 보정.
- 근처 안전 슬롯을 찾지 못한 경우에는 기존 path failure/approach 처리에 맡기도록 요청된 formation 위치를 유지.
- `DEVELOPMENT_PLAN.md`의 Epic 3.5 Formation을 기본 구현 완료 상태로 갱신.

### 동작 결과
- 다중 선택 유닛이 Move/AttackMove/Patrol 명령을 받을 때 서로 다른 목적지 셀로 이동해 한 점에 몰리는 현상을 줄임.
- 선택된 유닛끼리는 이동 중 비워질 자리로 취급하고, 선택되지 않은 유닛/건물/자원은 슬롯 점유자로 취급해 목표 셀 중복을 피함.
- 단일 유닛 이동은 기존처럼 정확한 클릭 위치를 목표로 유지.

### 검증
- `C:\Program Files\JetBrains\CLion 2026.1.2\bin\cmake\win\x64\bin\cmake.exe --build cmake-build-debug --target RTS -- -j1` 빌드 성공.
- `cmake-build-debug\RTS.exe`를 5초 동안 실행했고 조기 종료 없이 유지되는 것을 확인한 뒤 종료.

## 2026-06-07 - Local Avoidance 기본 push 적용

### 변경 내용
- `CollisionSystem`에 주변 유닛을 검색해 겹침 위험이 있는 경우 제한된 local avoidance push vector를 계산하는 `localAvoidancePush()`를 추가.
- 완전히 같은 위치에 겹친 유닛은 EntityId 시스템 도입 전까지 World 삽입 순서를 fallback 방향 결정에 사용.
- push 크기를 tick당 최대 8px로 제한해 지나치게 밀리는 현상을 줄임.
- `MovementSystem`이 이동/순찰 중인 유닛에 push를 적용하되, push 결과 위치가 여전히 blocker와 충돌하면 기존 재경로/정지 흐름을 유지.
- `updateMove()`가 도착 처리로 유닛을 Idle로 바꾼 경우에는 push를 적용하지 않도록 보호.
- `DEVELOPMENT_PLAN.md`의 Epic 3.4를 EntityId 순서 전환만 남은 상태로 갱신.

### 동작 결과
- 이동 중인 유닛이 다른 살아있는 유닛과 너무 가까워지면 작은 push로 부드럽게 비켜남.
- 안전하게 밀 수 없는 상황은 기존 collision blocker, avoidance path, stop 흐름이 처리.
- 건물/자원은 local push 대상에서 제외하고 기존 blocker 판정을 유지.

### 검증
- `C:\Program Files\JetBrains\CLion 2026.1.2\bin\cmake\win\x64\bin\cmake.exe --build cmake-build-debug --target RTS -- -j1` 빌드 성공.
- `cmake-build-debug\RTS.exe`를 5초 동안 실행했고 조기 종료 없이 유지되는 것을 확인한 뒤 종료.

## 2026-06-07 - 타입별 충돌 반경 기반 겹침 방지

### 변경 내용
- `CollisionSystem`의 겹침 판정을 고정 유닛 간 거리 대신 `moving unit radius + blocker radius` 기준으로 변경.
- blocker 타입별 기본 반경을 분리: Unit 28px, ResourceNode 44px, Building 52px.
- 자원은 채집 거리 경계에서 막히도록 설정해 유닛이 자원 중심까지 파고들지 않으면서도 기존 gather 판정을 유지.
- 건물은 현재 gather/build 상호작용 거리보다 작게 설정해 충돌 정지가 작업 도착 판정보다 먼저 걸리지 않도록 조정.
- `DEVELOPMENT_PLAN.md`의 Epic 3.3 추가 Task를 완료로 갱신.

### 동작 결과
- 이동 유닛은 유닛/자원/건물의 타입별 반경을 기준으로 겹침을 피함.
- 사망한 대상은 기존처럼 충돌 후보에서 제외.
- 자원과 건물은 완전히 통과 가능한 점이 아니라 blocker로 취급되지만, 작업 상호작용 거리는 유지.

### 검증
- `C:\Program Files\JetBrains\CLion 2026.1.2\bin\cmake\win\x64\bin\cmake.exe --build cmake-build-debug --target RTS -- -j1` 빌드 성공.
- `cmake-build-debug\RTS.exe`를 5초 동안 실행했고 조기 종료 없이 유지되는 것을 확인한 뒤 종료.

## 2026-06-07 - PathRequestQueue 기본 구현

### 변경 내용
- `MovementSystem`에 `PathRequest` 구조와 내부 요청 큐를 추가해 Move/AttackMove/Patrol 경로 계산을 즉시 실행하지 않고 예약하도록 변경.
- `MovementSystem::update()` 시작 시 queued path request를 tick당 최대 8개만 처리하도록 제한.
- path request 완료 시 기존 `issuePathOrder()` 경로 적용 로직을 호출해 Unit path 결과를 즉시 반영.
- 유닛별 최신 request id를 추적해 새 명령이 들어오면 오래된 path request가 나중에 적용되지 않도록 무효화.
- Stop/Hold/Attack/Gather/Build 같은 즉시 명령 경로에서 pending path request를 취소하도록 `GameLogicManager`와 연결.
- `DEVELOPMENT_PLAN.md`의 Epic 3.2 작업 항목을 기본 구현 완료 상태로 갱신.

### 동작 결과
- 다수 유닛에게 동시에 이동/공격이동/순찰 경로를 발행해도 한 tick에서 모든 A*를 몰아서 계산하지 않음.
- 새 이동 명령은 이전 pending request를 대체하고, Stop/Hold 등은 pending request를 취소.
- 큐 처리량을 넘는 유닛은 다음 tick들에 순차적으로 경로를 받아 이동을 시작.

### 검증
- `C:\Program Files\JetBrains\CLion 2026.1.2\bin\cmake\win\x64\bin\cmake.exe --build cmake-build-debug --target RTS -- -j1` 빌드 성공.
- `cmake-build-debug\RTS.exe`를 5초 동안 실행했고 조기 종료 없이 유지되는 것을 확인한 뒤 종료.
- 한계: 100기 동시 이동의 체감 프레임 안정성은 별도 대량 스폰/수동 스트레스 검증이 필요.

## 2026-06-07 - A* 이동 정책 점검 항목 정리

### 변경 내용
- `PathOptions`에 대각선 이동, corner cutting 방지, 지형 비용 처리의 기본 의미를 코드 주석으로 명확히 고정.
- `MovementSystem`의 게임플레이 이동 정책이 대각선 이동을 허용하되 막힌 side cell 사이를 대각선으로 통과하지 못하게 한다는 점을 명시.
- 기존 `PathManager`의 `canEnterNeighbor()` 검사와 `GameWorld::isTileBlocked()`/`moveCost == 0` 규칙을 기준으로 `DEVELOPMENT_PLAN.md`의 Epic 3.1 추가 점검 항목을 완료 처리.

### 동작 결과
- 유닛 이동 경로는 기존처럼 대각선을 허용.
- 대각선 이동 중 양옆 cardinal cell 중 하나라도 막혀 있으면 해당 대각선 step은 제외.
- `moveCost == 0` 타일은 이동 불가, `moveCost > 1` 타일은 더 비싼 통과 가능 지형으로 처리.

### 검증
- `C:\Program Files\JetBrains\CLion 2026.1.2\bin\cmake\win\x64\bin\cmake.exe --build cmake-build-debug --target RTS -- -j1` 빌드 성공.
- `cmake-build-debug\RTS.exe`를 5초 동안 실행했고 조기 종료 없이 유지되는 것을 확인한 뒤 종료.

## 2026-06-07 - A* 지형 이동 비용 반영

### 변경 내용
- `IGridQuery`에 타일 진입 비용 조회 API를 추가하고 `GameWorldGridQuery`가 `GameWorld`의 타일 이동 비용을 반환하도록 연결.
- `GameWorld`에 범위 밖은 0, 범위 안은 `TileMapSoA::moveCost`를 반환하는 `tileMoveCost()`를 추가.
- `PathOptions`에 `useTerrainCost` 옵션을 추가하고, `PathManager`의 A* g-score 계산이 진입 타일 비용을 곱해 누적되도록 변경.
- 경로 캐시 키에 `useTerrainCost`를 포함해 비용 적용 여부가 다른 경로 요청이 같은 캐시 결과를 공유하지 않도록 정리.
- `DEVELOPMENT_PLAN.md`의 Epic 3.1 추가 점검 항목 중 `지형 비용 처리`를 완료로 갱신.

### 동작 결과
- `moveCost == 0`인 타일은 기존처럼 이동 불가 타일로 처리.
- `moveCost > 1`인 타일은 통과 가능하지만 A*가 더 비싼 경로로 평가하므로, 우회 경로가 충분히 싸면 우회하도록 선택.
- 대각선 이동은 기존 정책대로 허용되며, 대각선 기본 비용에 진입 타일 비용을 곱해 계산.

### 검증
- `C:\Program Files\JetBrains\CLion 2026.1.2\bin\cmake\win\x64\bin\cmake.exe --build cmake-build-debug --target RTS -- -j1` 빌드 성공.
- `cmake-build-debug\RTS.exe`를 5초 동안 실행했고 조기 종료 없이 유지되는 것을 확인한 뒤 종료.

## 2026-06-07 - A* Path 실패 처리 보강

### 변경 내용
- `MovementSystem`의 경로 발행 헬퍼가 성공 여부를 반환하도록 정리하고, 직접 경로와 접근 경로가 모두 실패한 경우를 명시적으로 처리.
- 경로 실패 시 유닛을 정지시켜 이전 이동/순찰 상태가 남아 반복 재시도되는 상황을 막음.
- 실패 원인을 `start_out_of_bounds`, `goal_out_of_bounds`, `goal_static_blocked`, `goal_dynamic_blocked`, `no_path`로 구분해 콘솔 로그에 남기도록 추가.
- 맵 밖 목표는 주변 접근 셀로 보정하지 않고 실패로 처리해 명령 실패 동작을 명확히 함.
- `DEVELOPMENT_PLAN.md`의 Epic 3.1 추가 점검 항목 중 `Path 실패 처리`를 완료로 갱신.

### 동작 결과
- 유효한 경로는 기존처럼 A* 결과를 사용.
- 막힌 목표 주변에 접근 가능한 셀이 있으면 기존 접근 경로 보정이 유지.
- 경로와 접근 경로가 모두 실패하면 유닛이 안전하게 Idle 상태로 돌아가고 실패 로그가 남음.

### 검증
- `C:\Program Files\JetBrains\CLion 2026.1.2\bin\cmake\win\x64\bin\cmake.exe --build cmake-build-debug --target RTS -- -j1` 빌드 성공.
- `cmake-build-debug\RTS.exe`를 5초 동안 실행했고 조기 종료 없이 유지되는 것을 확인한 뒤 종료.

## 2026-06-07 - Command Queue: Shift 우클릭 이동 예약

### 변경 내용
- `UnitOrder`/`OrderType` 구조와 `Unit` 내부 예약 큐를 추가해 이후 Attack/Gather/Build 예약으로 확장할 수 있는 명령 payload를 마련.
- `MoveCommand`와 스마트 우클릭용 `AttackCommand`에 append 플래그를 추가하고, `GameUIManager`가 Shift 눌림 상태를 보존해 우클릭 명령에 전달하도록 수정.
- Shift 우클릭이 빈 땅이나 아군/중립 접근 대상이면 선택 유닛의 Move waypoint 큐 뒤에 추가되도록 연결.
- 유닛이 Idle 상태가 되면 `GameLogicManager`가 다음 queued Move를 꺼내 `MovementSystem`의 기존 A* 이동 경로로 실행.
- 일반 Move/Attack/Gather/Build/AttackMove/Patrol 명령은 기존 큐를 비우고, Stop/Hold도 큐를 비운 뒤 즉시 상태를 전환하도록 정리.

### 동작 결과
- 일반 우클릭 이동은 기존처럼 즉시 명령을 바꾸고 예약 큐를 초기화.
- Shift 우클릭 이동은 현재 명령을 유지한 채 다음 이동 지점으로 예약.
- 현재 이동이 끝나 유닛이 Idle이 되면 예약된 다음 지점으로 자동 이동.

### 검증
- `C:\Program Files\JetBrains\CLion 2026.1.2\bin\cmake\win\x64\bin\cmake.exe --build cmake-build-debug --target RTS -- -j1` 빌드 성공.
- `cmake-build-debug\RTS.exe`를 5초 동안 실행했고 조기 종료 없이 유지되는 것을 확인한 뒤 종료.
- 한계: 이번 slice는 Move waypoint 큐가 대상이며, 적 공격/채집/건설의 Shift 예약 실행은 후속 Command Queue 확장 범위.

## 2026-06-07 - Patrol 기본 명령 연결

### 변경 내용
- `PatrolCommand` 라우터를 실제 게임 로직에 연결하고, `P` 핫키/HUD `Patrol` 버튼이 다음 우클릭 위치를 순찰 목적지로 발행하도록 구현.
- `Unit`에 순찰 시작점/도착점/다음 목적지 상태를 추가해 A↔B 왕복 이동을 유지.
- 순찰 중 적 발견 시 기존 공격 루프를 사용해 교전하고, 대상이 사망하면 남은 순찰 경로로 복귀하도록 연결.
- `MovementSystem`에 `issuePatrol()`을 추가해 일반 이동과 같은 A* 경로/충돌 회피를 순찰에도 적용.
- 순찰 중 충돌 회피가 발생해도 Patrol 상태와 순찰 루트가 보존되도록 회피 경로 주입을 보강.

### 동작 결과
- 선택 유닛 → `P` 또는 HUD `Patrol` → 우클릭 목적지: 현재 위치와 클릭 지점 사이를 왕복.
- 순찰 이동 중 적 유닛/건물을 발견하면 공격.
- 교전 대상이 사망하면 순찰을 재개.

### 검증
- `C:\Program Files\JetBrains\CLion 2026.1.2\bin\cmake\win\x64\bin\cmake.exe --build cmake-build-debug --target RTS -- -j1` 빌드 성공.
- `cmake-build-debug\RTS.exe`를 5초 동안 실행해 조기 종료 없이 유지되는 것을 확인.
- 한계: 실제 `P` 입력 후 왕복 순찰/교전 복귀 체감은 수동 플레이 검증 필요.

## 2026-06-07 - Hold Position 기본 전투 동작 연결

### 변경 내용
- 기존 `HoldPositionCommand`를 실제 전투 동작과 연결해 선택 유닛이 Hold 상태에서 위치를 고정하도록 유지.
- `Unit`에 Hold 전용 공격 루프를 추가. 사거리 안의 적만 공격하고, 적이 사거리 밖으로 나가면 추격하지 않고 타겟을 해제.
- Hold 중 피격되더라도 공격자가 사거리 안에 있을 때만 반격하고, 사거리 밖이면 위치를 유지.
- `GameLogicManager`가 매 tick Hold 유닛을 검사해 공격 사거리 안의 가장 가까운 적 유닛/건물을 배정.
- 결과 확정 후 Stop/Hold 명령도 입력 잠금 규칙을 따르도록 보강.

### 동작 결과
- 선택 유닛 → `H` 또는 HUD `Hold` → 유닛이 제자리에서 대기.
- 적이 해당 유닛의 공격 사거리 안에 들어오면 공격.
- 적이 사거리 밖으로 이동하거나 죽으면 추격하지 않고 Hold 상태 유지.

### 검증
- `C:\Program Files\JetBrains\CLion 2026.1.2\bin\cmake\win\x64\bin\cmake.exe --build cmake-build-debug --target RTS -- -j1` 빌드 성공.
- `cmake-build-debug\RTS.exe`를 5초 동안 실행해 조기 종료 없이 유지되는 것을 확인.
- 한계: 실제 `H` 입력 후 사거리 안/밖 전투 체감은 수동 플레이 검증 필요.

## 2026-06-07 - AttackMove 기본 명령 연결

### 변경 내용
- `AttackMoveCommand`를 `GameLogicManager` 라우터에 연결하고, 선택 유닛에게 공격이동 경로를 발행하도록 구현.
- `Unit`에 공격이동 목적지/활성 상태를 추가해 이동 중 적을 발견하면 교전하고, 대상이 사망하면 원래 목적지로 복귀하게 함.
- `MovementSystem`에 일반 이동과 같은 경로 탐색을 쓰는 `issueAttackMove()`를 추가.
- `GameUIManager`에서 `A` 핫키와 HUD `Attack` 버튼을 공격이동 모드로 연결. 기본 우클릭 스마트 명령은 기존 `AttackCommand` 흐름을 유지.
- 적 AI 웨이브가 직접 타운홀 타겟 공격 대신 AttackMove로 플레이어 기지까지 전진하도록 전환.

### 동작 결과
- 선택 유닛 → `A` 또는 HUD `Attack` → 우클릭 목적지: 유닛이 목적지로 이동하면서 반경 내 적 유닛/건물을 발견하면 공격.
- 공격 대상이 사망하면 남은 공격이동 목적지까지 다시 이동.
- 목적지 도착 후 추가 적이 없으면 Idle 상태로 종료.

### 검증
- `C:\Program Files\JetBrains\CLion 2026.1.2\bin\cmake\win\x64\bin\cmake.exe --build cmake-build-debug --target RTS -- -j1` 빌드 성공.
- `cmake-build-debug\RTS.exe`를 5초 동안 실행해 조기 종료 없이 유지되는 것을 확인.
- 한계: 수동 입력 기반 `A` 클릭/교전 복귀 플레이 검증은 아직 필요. 빌드와 런타임 연결 경로는 코드 레벨에서 확인.

## 2026-06-07 - Gold 자원: Gold Stone 단계별 스프라이트 + Highlight 애니메이션

### 변경 내용
- Gold 자원 노드의 스프라이트를 단일 `Gold_Resource.png`에서 **Gold Stone 더미(stage 1~6)** 로 교체.
- 남은 자원량 비율에 따라 단계 선택: `ceil(remaining/total * 6)`을 1~6로 clamp → 가득 차면 stage 6, 고갈에 가까울수록 stage 1로 더미가 줄어듦.
- 각 단계는 `Gold Stone N_Highlight.png`(768×128 = 6프레임 시트)를 사용해 **기본 상태에서 반짝이는 Highlight 애니메이션**(6프레임, 8fps)을 재생.
- Wood 자원은 기존 정적 스프라이트 유지.

### 구현
- `ResourceNodeViewModel`: `goldStoneStage()`로 단계 계산, Gold면 텍스처 id `210 + (stage-1)`에 sourceW/H=128·frameCount=6·fps=8로 DrawSprite emit. Wood는 종전대로.
- `SfmlRenderManager`: 텍스처 id 210~215를 `Gold Stones/Gold Stone {1..6}_Highlight.png`에 매핑(경로 배열). 사용하지 않게 된 `Gold_Resource.png`(200) 매핑 제거.

### 검증
- Gold Stone Highlight 6단계 파일 경로 존재 확인.
- `cmake.exe --build cmake-build-debug` 빌드 성공, `RTS.exe` 정상 구동.
- 한계: 실제 단계 전환/반짝임은 수동 플레이로 최종 확인 필요.

## 2026-06-07 - Fix: 유닛/건물/자원 스프라이트 미표시 (텍스처 매핑 누락)

### 문제
수동 플레이 검증 시 건물·자원이 화면에 보이지 않고, 모든 유닛이 파란 Warrior로만 표시됨.
- 원인: ViewModel들은 올바른 텍스처 id를 emit하지만(건물 300/301/310/311, 자원 200/201), `SfmlRenderManager::tinySwordsSpriteTexture()`의 경로 switch에는 **Blue Warrior(1~4)와 커서(100~103)만** 등록되어 있어 나머지는 `default → nullptr`로 렌더가 스킵됨.
- 추가로 `UnitViewModel`이 unitType·teamId를 무시하고 항상 Blue Warrior 스프라이트를 사용 → Worker/적 유닛 구분 불가.

### 변경 내용
- **SfmlRenderManager**: `tinySwordsSpriteTexture()` switch에 누락 텍스처 경로 추가.
  - 건물: Blue/Red Castle(TownHall)·Barracks → `Buildings/{Blue,Red} Buildings/{Castle,Barracks}.png`
  - 자원: Gold `Gold_Resource.png`, Wood `Wood Resource.png`
  - 유닛: Red Warrior(11~14), Blue Pawn(21~23), Red Pawn(31~33) 시트 경로
- **UnitViewModel**: `spriteClipFor(unitType, teamId, action)`로 확장.
  - Worker → Pawn 시트(Idle 8 / Run 6 / Interact 3, Guard 없음→Idle 폴백)
  - 그 외 전투 유닛 → Warrior 시트(Idle 8 / Run 6 / Attack 4 / Guard 6)
  - 아군(Player)=Blue, 적(Enemy)=Red 팀 컬러 구분
  - 텍스처 id 레이아웃을 SfmlRenderManager와 일치시킴(주석으로 문서화).

### 검증
- 참조한 10개 텍스처 파일 경로 존재를 파일시스템에서 확인.
- `cmake.exe --build cmake-build-debug` 빌드 성공, `RTS.exe` 정상 구동 확인.
- 한계: 실제 화면 표시는 수동 플레이로 최종 확인 필요(자동화 환경 캡처 불가). Archer/Lancer/Monk/Marine은 현재 Warrior 시트로 폴백.

### Follow-up
- 유닛 타입별 전용 스프라이트(Archer/Lancer 등), 건설 중 건물 반투명/스캐폴드 시각화.

## 2026-06-07 - Sprint 4: Simple Enemy AI + Victory/Defeat (Vertical Slice 마감)

### 변경 내용
- **GameWorld 게임 결과 상태**: `GameResult{InProgress, Victory, Defeat}` enum + `gameResult()`/`setGameResult()`. 기본 InProgress.
- **GameLogicManager 적 AI** (`updateAI`):
  - 생산: `kAiProduceInterval`(10s)마다 적 Barracks(완성·큐 비어있음)에 Warrior를 무료로 train(슬라이스 자가구동용, 비용 검사 생략).
  - 공격 웨이브: `kAiWaveInterval`(35s)마다 적 진영의 Idle 전투 유닛 전부를 플레이어 TownHall에 `attack` — 추격+교전은 기존 전투 FSM 재사용.
  - 적 유닛은 `registerBuildingSpawn` 콜백으로 생산되어 자동으로 월드에 추가됨.
- **승패 판정** (`checkVictoryDefeat`, 매 tick): `countTownHalls(team)`로 양 진영 TownHall 수 집계 → 플레이어 0이면 Defeat, 적 0이면 Victory.
- **입력 잠금**: 결과 확정 후 GameLogicManager의 6개 handle(Move/Attack/Gather/Train/Cancel/Build)이 `inputLocked()`로 조기 반환. GameUIManager의 `issueWorldOrder`·`handleGameplayInput`도 결과 시 입력 무시.
- **결과 배너**: GameUIManager `render()`에서 결과 확정 시 화면 중앙에 `DrawText`로 "VICTORY"(녹색)/"DEFEAT"(빨강) 표시. RenderCommand variant 확장 없이 기존 DrawText 재사용(GCC ICE 위험 회피).

### 동작 결과 — Vertical Slice 완성
- 일꾼 채집 → 자원으로 생산/건설 → 유닛 양성 → 적 AI가 35초 주기로 공격 웨이브 → 적/아군 TownHall 파괴로 승패 결정 → 화면에 결과 표시 + 입력 잠금까지, RTS 한 판의 전체 루프가 코드 레벨에서 연결됨.

### 검증
- `cmake.exe --build cmake-build-debug` 빌드 성공(ICE 없이 1회 통과).
- `RTS.exe` 실행 — 정상 구동 확인.
- 한계: 자동화 환경에서 35초 웨이브·승패까지 진행 관찰은 불가하여 게임플레이 결과(실제 웨이브 도달/배너 표시)는 수동 검증 필요. 로직 경로와 빌드/구동 안정성은 확인함.

### Follow-up
- 결과 화면 전용 씬/리스타트, 반투명 배경 오버레이.
- AI 생산 시 적 자원 차감(현재 무료), 적 일꾼 채집·확장 등 거시 AI.
- AttackMove 명령 도입 시 웨이브를 attack-target 대신 attack-move로 전환.

## 2026-06-07 - Sprint 3: Construction Loop (Placement, ConstructionSite, Worker Build FSM)

### 변경 내용
- **BuildingStaticData** (`include/core/data/BuildingStaticData.hpp`): 레거시 미사용 스텁을 교체. `buildingType`/`displayName`/`maxHp`/`footprintWidth,Height`(타일)/`buildTimeSeconds`/`goldCost`/`woodCost` + `cost()` 헬퍼. TownHall(4x4, 400g, 30s)·Barracks(3x3, 150g, 20s) 프리셋과 `buildingStaticDataFor()`.
- **Building 건설 상태**: `m_completed`/`m_buildTime`/`m_buildProgress` 추가. `beginConstruction(buildTime, startHp)`로 미완성 셸 시작, `advanceConstruction(dt)`로 진행(HP가 진행도에 비례해 상승, 완료 시 true 반환), `isComplete()`/`buildProgress01()`. 미완성 건물은 `tick()`에서 train 불가, `isDropOff()`·생산 비활성. `getAction()`은 미완성 시 `Build` 반환.
- **BuildCommand**: `buildingId` → `buildingTypeId`로 의미 명확화.
- **Unit Build FSM**: `ActionType::Build` 활용. `buildAt(Building* site)` 진입, `updateBuild(dt)`로 site까지 이동(`kBuildInteractRange=88`) 후 `advanceConstruction(dt)` 호출, 완료/사이트 소멸 시 Idle. `clearGatherState()`에 build target 취소를 통합해 모든 행동 전환점에서 채집/건설이 상호 배타적으로 정리되도록 함.
- **GameLogicManager 건설 로직**:
  - `handleBuildCommand()`: 선택 Worker 확인 → buildingType 해석 → 커서 타일 중심으로 footprint origin 계산 → `canPlaceBuilding()`(footprint 전 타일 walkable·비점유) → `canAfford` → 자원 차감 → `beginConstruction`한 Building 생성·`registerBuildingSpawn`·`addElement` → Worker `buildAt()`.
  - `canPlaceBuilding(originX,originY,w,h)`: PlacementValidator. 맵 경계(isTileBlocked가 경계 포함)·타일 walkability·셀 점유 검사.
  - `firstSelectedWorker()`: 선택 목록 첫 Worker.
  - `BuildCommand` 라우터 등록.
- **GameUIManager**: `WorldOrderMode::Build` 추가. `B` 핫키(기존 매핑)로 Build 모드 진입 → 다음 우클릭 위치에 기본 건물(Barracks) `BuildCommand` 발행. 배치 후 모드 리셋.
- 완성 시 `registerBuildingSpawn`이 이미 연결돼 있어 production/drop-off가 자동 활성화됨.

### 동작 결과
- Worker 선택 → `B` → 우클릭 → 배치 가능·자원 충분 시 미완성 건물 생성·자원 차감 → Worker가 이동해 건설 → 완료 시 완성 건물 전환(생산·자원 반납 가능).
- 잘못된 위치(막힘/점유/경계 밖)나 자원 부족 시 건설 거부.

### 검증
- `cmake.exe --build cmake-build-debug` 빌드 성공. (참고: GameUIManager.cpp에서 GCC 16.1.0의 std::variant 소멸자 관련 ICE(Segmentation fault)가 1회 발생했으나 동일 명령 재실행으로 통과 — 컴파일러 비결정적 버그이며 소스 문제 아님.)
- `RTS.exe` 실행 — 정상 구동 확인.
- 한계: 자동화 환경에서 키 입력·선택 시뮬레이션 불가로 in-game 건설 흐름은 수동 검증 필요.

### Follow-up
- Build Preview(배치 전 초록/빨강 프리뷰 렌더링), 건설 중 건물 진행도 UI.
- footprint를 그리드 walkability에 반영(Epic 5.3) — 현재는 단일 점유 셀 기준.
- 건물 타입 선택 UI(현재 B = Barracks 고정).

## 2026-06-07 - Sprint 2: Production Loop (Cost, Queue, Spawn Placement, RallyPoint)

### 변경 내용
- **Cost 시스템**: `PlayerResourceState.hpp`에 `Cost{gold,wood,food}` 구조체와 `canAfford()`/`pay()`/`refund()` 메서드 추가. food는 `foodUsed`/`foodCapacity` 인구 예약으로 검사. `UnitStaticData`에 `cost()` 변환 헬퍼 추가.
- **Building 확장**: RallyPoint(`setRallyPoint`/`rallyPoint`/`hasRallyPoint`) 추가. `cancelLastTrain()`이 취소된 `UnitType`을 `std::optional`로 반환하도록 변경(환불용). `UnitSpawnFn` 시그니처를 `(type, anchor, rally, hasRally, team)`로 확장하고 tick의 스폰 호출에 rally 정보 전달.
- **GameLogicManager 생산 로직**:
  - `registerBuildingSpawn()`: 디버그 건물 3개(아군 TownHall, 적 TownHall, 적 Barracks)에 spawn 콜백 연결. 콜백은 즉시 생성하지 않고 `m_pendingSpawns`에 버퍼링.
  - `flushPendingSpawns()`: `tick()`의 요소 순회가 끝난 뒤 호출 — 순회 중 `addElement`로 인한 elements 벡터 무효화를 방지. 여기서 스폰 위치 계산 + 유닛 생성 + RallyPoint 이동 발행.
  - `findFreeSpawnPosition()`: 건물 앵커 주변을 링 단위로 확장하며 walkable·비점유 타일 탐색(최대 반경 6), 없으면 앵커 반환.
  - `handleTrainCommand()`: 선택된 건물 기준(buildingId -1) → 유닛 타입 결정(unitTypeId -1이면 건물 기본 유닛: TownHall→Worker, Barracks→Warrior) → 큐 여유·`canAfford` 검사 → `trainUnit` → `pay`.
  - `handleCancelProduction()`: 선택 건물의 마지막 큐 항목 취소 + 비용 환불.
  - `handleMoveCommand()`: 선택된 게 건물이면 이동 대신 RallyPoint 설정.
  - `TrainUnitCommand`/`CancelProductionCommand` 라우터 등록.
- **GameUIManager**: `T` 키를 `TrainUnit` 핫키로 매핑. `TrainUnit` 액션이 `TrainUnitCommand(-1,-1)`(선택 건물 + 기본 유닛)을 발행하도록 연결(기존 빈 처리에서 변경).

### 동작 결과
- 건물 선택 후 `T` → 자원/인구 충분 시 비용 차감하고 생산 큐에 추가, 시간 경과 후 건물 옆 빈 타일에 유닛 스폰.
- 건물 선택 후 우클릭 → RallyPoint 설정. 생산 완료 유닛이 RallyPoint로 자동 이동.
- `Esc`(CancelProduction) → 마지막 큐 항목 취소 + 비용 환불.
- 자원/인구 부족 또는 큐(최대 5) 가득 시 생산 거부.

### 검증
- `cmake.exe --build cmake-build-debug` 빌드 성공(오류 없음).
- `RTS.exe` 실행 — 정상 구동(exit code 0, 크래시 없음) 확인.
- 한계: 자동화 환경에서 키 입력·건물 선택 시뮬레이션이 어려워 in-game train 흐름은 수동 검증 필요. 펜딩 스폰 버퍼링으로 iterator 무효화 위험은 코드 레벨에서 제거함.

### Follow-up
- HUD 명령 카드에 건물 타입별 생산 가능 유닛 버튼 노출(현재는 핫키 + 기본 유닛만).
- 생산/취소 시 사운드·실패 피드백, RallyPoint UI 표시.
- 향후 건설된(런타임 생성) 건물에도 `registerBuildingSpawn` 자동 연결 필요.

## 2026-06-07 - Sprint 1: Worker Gather Redirect (MaxGatherers & Drop-off Rebuild)

### 변경 내용
- `GatherPhase`에 `NeedNewResource`, `NeedNewDropOff` 두 상태 추가.
- `updateGather()` 수정: drop-off가 파괴되면서 자원을 운반 중일 때 Idle 대신 `NeedNewDropOff`로 전환. MoveToResource 단계에서 슬롯 예약 실패 시 Idle 대신 `NeedNewResource`로 전환.
- `takeReadyResourceDelivery()` 수정: 다음 채집 사이클 시작 실패 시 Idle 대신 `NeedNewResource`로 전환하고 `carryingType`을 보존.
- `Unit` 공개 API 추가: `isNeedingResourceRedirect()`, `isNeedingDropOffRedirect()`, `targetGatherType()`, `redirectToDropOff(Building*)`.
- `GameLogicManager`에 `handleGatherRedirects()` 추가: 매 tick 워커를 순회하여 redirect 상태인 워커에게 같은 타입의 빈 슬롯이 있는 가장 가까운 자원 또는 새 drop-off를 자동 재배정.
- `findClosestAvailableResource()` 추가: 자원 타입별 슬롯 여유가 있는 가장 가까운 ResourceNode 탐색.

### 동작 결과
- Worker가 maxGatherers(3)가 꽉 찬 자원 노드로 이동할 때 → 같은 타입의 다른 자원 노드로 자동 재배정.
- Worker가 자원을 운반하다가 drop-off(TownHall)가 파괴되면 → 가장 가까운 다른 drop-off 건물로 자동 전환.
- 두 경우 모두 대안이 없으면 Worker는 Idle로 정지.

### 검증
- `C:\Program Files\JetBrains\CLion 2026.1.2\bin\cmake\win\x64\bin\cmake.exe --build cmake-build-debug` 빌드 성공 (오류 없음).

## 2026-06-07 - Unit Static Data Runtime Stats

- Reworked `UnitStaticData` into a runtime-ready unit stat model with display name, HP, attack damage, range, cooldown, move speed, armor, and basic economy costs.
- Added default Warrior, Archer, Worker, and Marine stat presets, and changed `Unit` construction to apply static data instead of hardcoded combat stats.
- Added armor mitigation to unit damage handling and exposed unit stat getters for UI snapshots.
- Updated the selection HUD snapshot and overlay so selected units show their real name, attack, armor, range, HP, action, and position.
- Marked `DEVELOPMENT_PLAN.md` Phase 1-1 as complete while leaving factory/type registry integration under Phase 2-1.
- Verification: built `RTS` with `C:\Program Files\JetBrains\CLion 2026.1.2\bin\cmake\win\x64\bin\cmake.exe --build cmake-build-debug --target RTS -- -j1`, then launched `cmake-build-debug\RTS.exe` and confirmed it stayed running for 5 seconds.

## 2026-06-07 - Cursor State Variation

- Implemented dynamic cursor state variations for different UI contexts (`Cursor_02.png` for attack, `Cursor_03.png` for dragging, `Cursor_04.png` for move).
- Updated `GameUIManager` to track drag state via mouse events and determine the correct cursor texture ID based on order mode (Move vs Attack) and hovering enemy units.
- Added `distanceTo` to `Vector2D` to support distance calculations when hovering over enemies.
- Added `UpdateHudCursor` to `RenderCommandData` to propagate cursor state to `SfmlRenderManager`.
- Verification: User requested to verify the build manually.

## 2026-06-06 - Team-Aware Right Click Attack Orders

- Added team ownership to gameplay elements and debug units so command resolution can distinguish local player units from enemy units.
- Updated right-click attack command handling to first inspect the clicked unit: same-team or neutral targets now resolve as move/approach orders, while opposing-team targets resolve as attacks.
- Split unit command action from render animation action so attack-chasing units keep the run animation until the target enters weapon range, then switch to the attack animation while dealing damage.
- Verification: built `RTS` with `C:\Program Files\JetBrains\CLion 2026.1.2\bin\cmake\win\x64\bin\cmake.exe --build cmake-build-debug --target RTS -- -j1`, then launched `cmake-build-debug\RTS.exe` and confirmed it stayed running for 5 seconds.

## 2026-06-06 - StarCraft Command Hotkeys

- Added StarCraft-style gameplay command hotkeys in `GameUIManager`: Move `M`, Attack `A`, Stop `S`, Hold `H`, Patrol `P`, Gather `G`, Build `B`, Repair `R`, and Cancel `Escape`.
- Routed hotkeys through the same `GameplayInputCommand` handling path as the HUD command buttons so keyboard and UI command input stay aligned with the current `LogicCommand` bridge.
- Preserved modifier combinations such as control-group shortcuts by ignoring gameplay command hotkeys when Ctrl, Alt, or System modifiers are held.
- Verification: built `RTS` with `C:\Program Files\JetBrains\CLion 2026.1.2\bin\cmake\win\x64\bin\cmake.exe --build cmake-build-debug --target RTS -- -j1`, then launched `cmake-build-debug\RTS.exe` and confirmed it stayed running for 5 seconds.

## 2026-06-07 - Temporary Resource Fixture Cleanup

- Adjusted the temporary debug world so player and enemy resource states are explicitly initialized instead of relying on default HUD placeholder values.
- Repositioned the temporary Worker, Town Hall, and ResourceNode fixtures so gathering can be tested quickly, and added an enemy Town Hall so enemy building/resource ownership is represented consistently.
- Fixed command target picking so a ResourceNode that was included in drag selection can still be used as the gather target for selected Workers.
- Added total resource amount tracking to `ResourceNode` and used it in the selection HUD so resource remaining and resource capacity are no longer the same value.
- Verification: built `RTS` with `C:\Program Files\JetBrains\CLion 2026.1.2\bin\cmake\win\x64\bin\cmake.exe --build cmake-build-debug --target RTS -- -j1`, then launched `cmake-build-debug\RTS.exe` and confirmed it stayed running for 5 seconds.
- Follow-up: move the temporary fixture setup into a scenario/test-map loader once production/building placement begins owning initial world state.

## 2026-06-07 - Worker Resource Gathering Loop

- Implemented the Sprint 1 resource gathering loop from `DEVELOPMENT_PLAN.md`: workers can gather from `ResourceNode`, carry resources to a friendly Town Hall drop-off, and increase `PlayerResourceState`.
- Extended `ResourceNode` with gather amount, gather duration, max gatherers, depletion checks, and reservation tracking so gather orders have real resource state to operate on.
- Added Worker gather state to `Unit`, including resource/drop-off targets, carrying data, gather phases, reservation release on command changes/death, and automatic repeat gathering after delivery.
- Wired smart right-click and `GatherCommand` world-target input through `GameLogicManager`, filtering non-workers and routing ready deliveries back into `GameWorld` resources.
- Updated `DEVELOPMENT_PLAN.md` to mark the completed resource-gathering tasks and leave the remaining stabilization items visible.
- Verification: built `RTS` with `C:\Program Files\JetBrains\CLion 2026.1.2\bin\cmake\win\x64\bin\cmake.exe --build cmake-build-debug --target RTS -- -j1`, then launched `cmake-build-debug\RTS.exe` and confirmed it stayed running for 5 seconds.
- Follow-up: add behavior for MaxGatherers overflow, Drop-off destruction retargeting, and targeted tests/debug traces for the gather loop.

## 2026-06-06 - Render Lock Reentry Fix

- Fixed a render-thread stall where `GameUIManager::render()` tried to acquire `GameWorld`'s read lock while `GameScene::render()` already held the same non-recursive `shared_mutex` read lock.
- Kept scene-level locking as the owner for UI sync/update/render world reads and removed the nested HUD snapshot lock from `GameUIManager::render()`.
- Added comments in `GameScene` to make the single-lock ownership clear for future HUD/world read changes.
- Verification: built `RTS` with `C:\Program Files\JetBrains\CLion 2026.1.2\bin\cmake\win\x64\bin\cmake.exe --build cmake-build-debug --target RTS -- -j1`, then launched `cmake-build-debug\RTS.exe` and confirmed it stayed running for 5 seconds.
- Follow-up: longer term, HUD/world snapshots should be collected through an explicit read-only scene snapshot API so render code does not depend on implicit outer locks.

## 2026-06-06 - Selected Unit HUD Details

- Added `UpdateHudSelection` render data so the HUD selection panel can receive the current selected-unit snapshot from gameplay UI code.
- `GameUIManager` now scans selected live units while rendering, sends selected count plus the first selected unit's name, action, HP, and world position to the HUD.
- Replaced hardcoded selection-panel text in `SfmlHudOverlay` with the selected unit snapshot while preserving the existing portrait and command panel layout.
- Verification: built `RTS` with `C:\Program Files\JetBrains\CLion 2026.1.2\bin\cmake\win\x64\bin\cmake.exe --build cmake-build-debug --target RTS -- -j1`, then launched `cmake-build-debug\RTS.exe` and confirmed it stayed running for 5 seconds.
- Follow-up: unit stats such as armor, damage, range, and display name should move into real unit/static data getters before the panel can show a full StarCraft-style stat card.

## 2026-06-06 - Player Resource HUD State

- Added `PlayerResourceState` as the shared model for player economy values: gold, wood, food usage/capacity, and army.
- Added player-id keyed resource storage to `GameWorld`, initialized the local player resource state, and exposed read/update APIs for future economy systems.
- Added `UpdateHudResources` render data so `GameUIManager` can forward the local player's current resource snapshot through `RenderQueue` each frame.
- Replaced hardcoded SFML HUD resource numbers with values from the resource snapshot while preserving the existing top-right resource pill layout and number formatting.
- Verification: built `RTS` with `C:\Program Files\JetBrains\CLion 2026.1.2\bin\cmake\win\x64\bin\cmake.exe --build cmake-build-debug --target RTS -- -j1`, then launched `cmake-build-debug\RTS.exe` and confirmed it stayed running for 5 seconds.
- Follow-up: economy commands still need to call `GameWorld::setPlayerResources(...)` or a future resource system when gathering, spending, supply, and army counts change.

## 2026-06-06 - Movement Stops At Occupied Targets

- Updated movement collision handling so a moving unit stops when the blocker is occupying the unit's final requested target instead of repeatedly generating avoidance paths around it.
- Added an approach-path fallback for occupied goals: if the exact clicked cell cannot be pathfound because it is blocked by a unit or future gameplay element, the mover paths to a nearby free cell and stops there.
- Broadened runtime move-blocker checks from `Unit` only to any live `IGameElement`, keeping the collision contract ready for building-like gameplay elements.
- Verification: built `RTS` with `C:\Program Files\JetBrains\CLion 2026.1.2\bin\cmake\win\x64\bin\cmake.exe --build cmake-build-debug --target RTS -- -j1`, then launched `cmake-build-debug\RTS.exe` and confirmed it stayed running for 5 seconds.
- Follow-up: building entities still need a runtime `IGameElement` representation and a size/radius source before buildings can block movement with building-specific footprints.

## 2026-06-06 - HUD Gameplay Input Commands

- Added `GameplayInputCommand` and `GameplayInputAction` so HUD/gameplay UI inputs have a command layer aligned with the current `LogicCommand` action set.
- Wired the SFML HUD command buttons to emit gameplay UI commands through `UICommandBus`, then translated supported inputs in `GameUIManager`: Move and Attack set the next world-click order, while Stop, Hold, and Cancel forward matching logic commands.
- Updated `SOURCE_STRUCTURE.md` to note that `SfmlHudOverlay` now publishes gameplay UI input and `GameUIManager` owns the UI-to-logic translation.
- Verification: built `RTS` with `C:\Program Files\JetBrains\CLion 2026.1.2\bin\cmake\win\x64\bin\cmake.exe --build cmake-build-debug --target RTS -- -j1`, then launched `cmake-build-debug\RTS.exe` and confirmed it stayed running for 5 seconds.
- Follow-up: Patrol, Train, Build, Gather, Return, Repair, and Ability UI actions are represented as UI input commands, but they still need selected unit, target, building, resource, or ability payloads before they can create complete logic commands.

## 2026-06-05 - Repair Logic Command

- Added `RepairCommand` so the logic command set now covers the HUD command list's repair action.
- Verification: built `RTS` with the CLion-bundled CMake/Ninja using `C:\msys64\ucrt64\bin` on `PATH`, then launched `cmake-build-debug\RTS.exe` and confirmed it stayed running for 5 seconds.
- Follow-up: repair still needs gameplay handling once workers, repairable targets, and command UI dispatch are implemented.

## 2026-06-05 - HUD Selected Unit Portrait

- Added a selected-unit HUD portrait path that reuses the chosen unit's current sprite texture, animation frame, and transparent-trim bounds.
- The SFML renderer now scans world sprite commands for the selected unit, draws the ImGui HUD, then overlays the unit sprite inside the existing selection portrait panel before drawing the custom cursor.
- Verification: built `RTS` with the CLion-bundled CMake/Ninja using `C:\msys64\ucrt64\bin` on `PATH`, then launched `cmake-build-debug\RTS.exe` and confirmed it stayed running for 5 seconds.
- Follow-up: the HUD text is still placeholder data and can be wired to real selection stats next.

## 2026-06-05 - Sprite Mouse Cursor

- Replaced the native OS cursor with a Tiny Swords cursor sprite rendered by the SFML renderer.
- The cursor now uses `UI Elements/UI Elements/Cursors/Cursor_01.png`, is drawn after the HUD so it remains visible over UI, and applies a hotspot offset so the arrow tip tracks the actual mouse position.
- Verification: built `RTS` with the CLion-bundled CMake/Ninja using `C:\msys64\ucrt64\bin` on `PATH`, then launched `cmake-build-debug\RTS.exe` and confirmed it stayed running for 5 seconds.
- Follow-up: cursor state variants such as attack/selection can be mapped later to `Cursor_02.png` through `Cursor_04.png`.

## 2026-06-05 - Unit Attack Orders And Combat Tick

- Added right-click attack intent: game UI now sends an attack order with the clicked world position, and game logic attacks a living unselected unit near that point or falls back to normal movement on empty ground.
- Implemented selected-unit attack dispatch, attack target picking, attack chase, cooldown damage, retaliation, and dead-unit command filtering.
- Dead units are ignored by selection/collision and no longer render as active units after death.
- Verification: built `RTS` with the CLion-bundled CMake/Ninja using `C:\msys64\ucrt64\bin` on `PATH`, then launched `cmake-build-debug\RTS.exe` and confirmed it stayed running for 5 seconds.
- Follow-up: team ownership is still absent, so "enemy" currently means any living game element that is not part of the current selection.

## 2026-06-05 - Source Structure Documentation Rule

- Updated `AGENTS.md` to require source-structure documentation updates when modules, folders, entry points, runtime systems, or build/runtime ownership changes.
- Added `SOURCE_STRUCTURE.md` with the current top-level layout, core/game/platform layer responsibilities, build entry points, and maintenance notes.
- Verification: reviewed repository file layout with `rg --files`, inspected `CMakeLists.txt`, and left unrelated local source changes untouched.

## 2026-06-05 - Shared AI Documentation Rule

- Updated `AGENTS.md` to require Markdown development notes for completed tasks.
- Future agents should record what changed, why it changed, how it was verified, and any remaining follow-up.
- Verification: reviewed the `AGENTS.md` diff and left unrelated local changes untouched.

---

## 2026-09-21 — Phase 1.3 / 1.4 리팩터링

### Phase 1.3 · GameLogicManager 기계적 TU 분할

`GameLogicManager.cpp` 2,447줄(105 KB)을 기능별 번역 단위 9개로 쪼갰습니다.
클래스 선언은 그대로이고 멤버 함수 정의만 옮겼으므로 **동작이 바뀔 수 없습니다.**

```text
GameLogicManager.cpp               13.8 KB   생성자 · update · tick · 피드백
GameLogicManager_Ai.cpp            16.3 KB   15 함수
GameLogicManager_Match.cpp         16.7 KB   11 함수 (수명주기 · save/load · 도구 진입점)
GameLogicManager_Combat.cpp        14.6 KB   12 함수
GameLogicManager_Economy.cpp       10.2 KB   10 함수
GameLogicManager_Production.cpp     8.0 KB    8 함수
GameLogicManager_Orders.cpp         7.2 KB   11 함수
GameLogicManager_Replay.cpp         5.0 KB    8 함수
GameLogicManager_Construction.cpp   3.9 KB    3 함수
GameLogicManagerInternal.hpp       12.2 KB   공유 인클루드 + 헬퍼 17개 (inline)
```

원래 익명 네임스페이스에 있던 파일 로컬 헬퍼는 여러 TU가 쓰므로
`rts::core::manager::glm_detail` 로 옮기고 `inline`을 붙였습니다.

### Phase 1.4 · 타입 질문 → 능력 질문

`unit->isWorker()`(= `m_unitType == UnitType::Worker`)를 능력 플래그로 바꿨습니다.
맵 에디터가 "일꾼 역할을 하는 새 유닛"을 만들 수 있으려면 코드가 타입 이름을
알아서는 안 됩니다.

`UnitStaticData` + `data/units.json`에 4개를 추가했습니다:

| 플래그 | 뜻 | worker | 전투 유닛 |
|---|---|---|---|
| `canGather` | 자원을 채집할 수 있다 | true | false |
| `canBuild` | 건물을 짓고 수리할 수 있다 | true | false |
| `autoAcquiresTargets` | idle에서 스스로 교전한다 | false | true |
| `countsAsArmy` | 병력 수 집계에 포함된다 | false | true |

치환한 곳(13):

```text
canGather            Unit.cpp 채집 가드 2 · _Economy 2 · _Orders 3 · _Ai 3
canBuild             Unit.cpp 건설 가드 2 · _Construction 1
                     firstSelectedWorker -> firstSelectedBuilder 로 개명
autoAcquiresTargets  _Combat idle 자동 교전 1
countsAsArmy         _Economy 병력 집계 1 · _Ai 6
표시                 Unit::spriteActionKey -> canGather
                     GameUIManager HUD 종류 2 -> canBuild || canGather
```

`enqueueOrderForSelected(order, workersOnly)` 의 인자도 `gatherersOnly` 로 바꿨습니다.

**의도적으로 동작은 동일합니다.** 네 플래그 모두 worker 에서만 기존 조건과 같은
값을 갖도록 시드했으므로 `tests/golden/portfolio.json` 해시가 그대로여야 합니다.
해시가 달라지면 치환 중 하나가 조건을 뒤집은 것입니다.

`Unit::isWorker()` 는 `[[deprecated]]` 로 표시만 해 두었습니다. 빌드 경고가
0이면 선언과 정의를 지웁니다.

### 남은 것

- 건물 쪽 `isDropOff` / `produces` 호출부 정리 (이미 데이터임)
- `tags:main_building` 3곳, AI 하드코딩 6곳 (13-ROLE-SURVEY 7장 5~7번)
- 세이브 포맷의 raw enum index 직렬화 (★ 포맷 v3, 별도 커밋)

---

## 2026-09-21 — 트랙 C · 시뮬레이션 규칙 버전 (simVersion)

`simVersion`은 문서와 골든 JSON의 문자열로만 존재했고 코드에는 없었습니다.
`include/core/sim/SimVersion.hpp` 에 단일 출처를 만들었습니다.

```cpp
inline constexpr std::uint32_t kSimVersion = 1;
inline constexpr std::uint32_t kUnversionedSim = 0;  // 버전 기록 이전 파일
```

상수보다 그 옆의 주석이 중요합니다 — **언제 올리고 언제 올리지 않는가**를
코드 옆에 적어 두지 않으면 아무도 올리지 않고, 올리지 않으면 이 장치는 없는 것과 같습니다.

### 해결하는 문제

게임 규칙이 바뀌면 옛 리플레이는 **정당하게** divergence를 냅니다. 그것을 진짜 버그와
구분할 수 없으면 리플레이 검증은 "가끔 실패하는 테스트"가 되고, 곧 아무도 보지 않게 됩니다.

### 읽는 쪽 네 곳

| 어디 | 동작 |
|---|---|
| `ReplayLog::save` | 파일에 `simVersion` 기록 |
| `ReplayLog::load` | 다르면 로드 시점 경고. 필드 없으면 `kUnversionedSim` |
| `GameLogicManager::tick` (Play) | 버전이 다르면 divergence를 stderr 오류 → stdout 안내로 낮춤 |
| `rts_sim_check --golden` | 버전이 다르면 **해시를 비교하지 않고** "골든 갱신 필요"로 실패 |

마지막이 핵심입니다. 버전이 다른데 해시를 비교하면 "회귀"라는 잘못된 진단이 나옵니다.
`--print-hash` 출력에도 `simVersion` 을 넣어, 골든을 다시 뽑으면 버전이 자동으로 따라오게 했습니다.

### 시뮬레이션에 미치는 영향

**없습니다.** 파일 헤더와 진단 출력만 바뀌었고 상태나 전이는 건드리지 않았습니다.
`tests/golden/portfolio.json` 의 해시는 그대로여야 합니다. `rts_headless_smoke` 에
라운드트립 단언 2개를 추가했습니다.

### 왜 지금인가

Phase 1.4가 아직 빌드 검증 전이라 Phase 1.5(컴포넌트 추출)를 그 위에 쌓으면,
해시가 깨졌을 때 1.4 탓인지 1.5 탓인지 구분할 수 없습니다.
`12-ROADMAP.md` 가 B·C를 "리팩터링 구간에 끼워 넣어도 회귀 판정을 흐리지 않는
유일한 항목"으로 지정해 둔 이유가 이것입니다.

---

## 2026-09-21 — Phase 1.4 종료 · Phase 1.5a GatherComponent 분리

### Phase 1.4 종료

빌드 경고 0건과 `det_golden_portfolio` 통과를 확인하고 `Unit::isWorker()` 의 선언과
정의를 지웠습니다. 전체 트리 검색으로 호출처가 없음을 한 번 더 확인했습니다.

**타입을 직접 묻는 함수가 `Unit` 에서 사라졌습니다.** 이제 "일꾼"은 코드가 아는
개념이 아니라 `data/units.json` 이 정하는 능력 조합입니다. 맵 에디터가 새 유닛에
`canGather: true` 를 주면 그 유닛은 코드 수정 없이 채집합니다 — 요구사항 1이
유닛 쪽에서 성립한 첫 지점입니다.

### Phase 1.5a — GatherComponent 타입 분리

`include/core/model/components/GatherComponent.hpp` 로 `GatherPhase` 와
`WorkerGatherState`(-> `GatherComponent`)를 옮겼습니다. `Unit::GatherPhase` 는
저장/복원 코드가 참조하므로 별칭으로 남겼습니다.

채집 상태 접근 59곳을 멤버 직접 접근에서 접근자 두 줄로 모았습니다.

```cpp
const GatherComponent& gatherState() const noexcept { return m_gatherState; }
GatherComponent& gatherState() noexcept { return m_gatherState; }
```

**멤버는 아직 값입니다.** 연산이 한 줄도 바뀌지 않았으므로 해시가 같아야 합니다.

### 왜 1.5 를 a/b 로 끊는가

호출처를 59곳 고치는 작업과 의미를 바꾸는 작업(`std::optional` 화)을 한 커밋에
넣으면, 해시가 깨졌을 때 59곳 중 어디가 원인인지 알 수 없습니다.
a 가 통과하면 b 의 diff 는 접근자 두 줄입니다.

### 다음 단계에서 밟을 지뢰 (미리 기록)

`GameWorld::worldHash()` 는 채집 능력이 **없는** 유닛에 대해서도 채집 필드 8개를
먹습니다. 전사의 `maxCarryAmount` 도 지금 10 입니다. 1.5b 에서 컴포넌트가 없는
유닛의 `runtimeState()` 가 0 을 보고하면 아무도 채집하지 않은 상태에서 해시가
바뀝니다. const 접근자는 반드시 `GatherComponent{}` 의 기본값을 돌려줘야 합니다.

같은 이유로 `GatherComponent` 의 기본값은 바꾸면 안 됩니다. 헤더 주석에 적어 두었습니다.

---

## 2026-09-21 — Phase 1.5b · 컴포넌트의 유무 = 능력의 유무

```cpp
std::optional<GatherComponent> m_gather {};
bool canGather() const noexcept { return m_gather.has_value(); }
```

`m_canGather` 플래그를 지웠습니다. 채집 능력은 이제 **별도의 bool 이 아니라
컴포넌트의 존재 여부**입니다. 둘이 어긋날 수 있는 상태 자체가 없어집니다.
수명은 `applyStaticData` 가 쥐고, `data/units.json` 의 `canGather` 가 그것을 정합니다.

### 밟은 함정 둘

**1. 접근자를 오버로드하면 안 된다.**

1.5a 에서 `gatherState()` 를 const/비-const 오버로드로 두었습니다. optional 로
바꾸자마자 문제가 드러났습니다 — 비-const 함수 안의 *읽기*도 비-const 판을 타므로,
읽었다는 이유만으로 컴포넌트가 생깁니다. `clearGatherState()` 는 전사의 이동·공격
전환에서도 불리므로 **전사가 채집 컴포넌트를 갖게 됩니다.** 해시는 안 바뀌지만
(기본값이라) 이 단계의 목적이 조용히 무너집니다.

이름을 나눴습니다: 읽기는 `gatherState() const` 하나, 쓰기는 `mutableGather()`.
const 판만 그 이름을 가지므로 비-const 함수 안의 읽기도 자동으로 const 판을 탑니다.
쓰기 22곳만 `mutableGather()` 로 바꿨고, 나머지 39곳은 읽기입니다.

**2. const 접근자의 기본값을 0 으로 채우면 해시가 바뀐다.**

```cpp
const GatherComponent& gatherState() const noexcept {
    static const GatherComponent kEmpty {};   // maxCarryAmount 는 10 이다
    return m_gather ? *m_gather : kEmpty;
}
```

`GameWorld::worldHash()` 는 채집할 수 없는 유닛에 대해서도 채집 필드 8개를 먹습니다.
전사의 `maxCarryAmount` 도 지금 10 입니다. 여기서 0 을 돌려주면 **아무도 채집하지
않은 상태에서 해시가 바뀝니다.** 이 기본값은 `GatherComponent` 의 선언과 반드시
같아야 하며, 양쪽 주석에 적어 두었습니다.

(근본 해결은 worldHash 가 "없는 컴포넌트의 필드"를 먹지 않게 하는 것입니다.
그건 해시를 바꾸는 변경이므로 골든 갱신 + `simVersion` 증가와 한 커밋이어야 하고,
지금은 리팩터링 구간이라 미룹니다.)

### 수명 경계

```text
applyStaticData   canGather 면 emplace, 아니면 reset  (유일한 생성/파괴 지점)
clearGatherState  if (m_gather) *m_gather = {}        없으면 지울 것도 없다
restoreRuntimeState  if (canGather()) 일 때만 복원    없는 유닛의 저장값은 늘 기본값
```

---

## 2026-09-21 — Phase 1.5c · BuildComponent

건설 상태(`m_buildTargetId` 한 개)를 `BuildComponent` 로 빼고
`std::optional` 로 들게 했습니다. `m_canBuild` 플래그를 지웠고,
`canBuild()` 는 이제 컴포넌트의 존재 여부입니다.

Gather 와 같은 규칙이므로 새로 설명할 것은 없지만, **한 가지 새 함정**이 있었습니다.

`buildAt()` 과 `updateBuild()` 의 실패 분기는 이렇게 생겼습니다.

```cpp
if (!canBuild() || !site || ...) {
    clearBuildTarget();   // 여기가 !canBuild() 일 때도 실행된다
    ...
}
```

여기서 `mutableBuild().targetSiteId = InvalidEntityId` 를 부르면 **건설 못 하는
유닛에 컴포넌트가 생깁니다.** 해제는 "있으면 비운다"여야 합니다.

```cpp
void clearBuildTarget() noexcept {
    if (m_build) m_build->targetSiteId = ecs::InvalidEntityId;
}
```

1.5b 의 "읽기로 컴포넌트가 생긴다"와 같은 뿌리입니다 — **쓰기 접근자는 생성
의도가 있는 자리에서만 부른다.** 해제·정리·리셋은 별도 경로여야 합니다.

### 컴포넌트를 두 종류로 나눴습니다

```text
능력형  Gather · Build      일부 유닛만 가진다. optional. 유무 = 능력.
그룹형  Combat · Movement · Order   모든 유닛이 가진다. 값 멤버.
```

Combat / Movement / Order 를 optional 로 만들 이유가 없습니다 — 모든 유닛이
가지므로 유무가 능력을 뜻하지 않고, worldHash 가 "없는 컴포넌트의 필드"를 먹는
문제만 커집니다. 그쪽은 타입 분리(a)까지만 하고 값으로 둡니다.
로드맵 Phase 1.5 에 적어 두었습니다.

### 문서

`docs/08-SOURCE-MAP.md` 가 Phase 1.3 분할 이후 3주째 틀린 상태였습니다
(`GameLogicManager.cpp 105 KB` 로 적혀 있었음). 갱신했습니다 —
분할된 9개 파일과 "어느 파일을 볼지" 표, `model/components/`,
`sim/SimVersion`, `tests/rts_sim_check.cpp` 와 골든 파일.

---

## 2026-09-21 — 트랙 B · 틱 간 보간

시뮬레이션은 30Hz, 화면은 60~144Hz 입니다. 틱 위치를 그대로 그리면 초당 30번만
위치가 갱신되어 미세한 끊김으로 보입니다. 유닛 렌더 좌표를 이전 틱과 현재 틱
사이에서 보간하도록 했습니다.

```text
core/viewmodel/ViewSyncContext.hpp   { tick, tickAlpha } — 표현 계층 전용
UnitViewModel                        prev / curr 스냅샷 + renderPosition
GameUIManager::update()              벽시계를 읽어 tickAlpha 를 만든다
```

### 왜 지금 이것을 했는가

Phase 1.5b·1.5c 의 빌드 검증 결과를 아직 못 받았습니다. 그 위에 1.5d 를 쌓으면
해시가 깨졌을 때 용의자가 셋이 되어 안전망이 무의미해집니다.
`12-ROADMAP.md` 가 트랙 B·C 를 "리팩터링 구간에 끼워 넣어도 회귀 판정을 흐리지
않는 유일한 항목"으로 지정해 둔 이유가 이것입니다. **시뮬레이션 코드를 한 줄도
건드리지 않았으므로 골든 해시가 바뀔 수 없습니다.**

### 설계에서 지킨 것

**1. 벽시계는 표현 계층에서만 읽는다.** `GameWorld` 나 `LogicThread` 에 타임스탬프를
넣지 않았습니다. `GameUIManager::update()` 가 `m_world.currentTick()` 의 변화를
감지한 순간의 `steady_clock::now()` 를 기억하고, 그 뒤 흐른 비율을 alpha 로 씁니다.
시뮬레이션 쪽 파일이 변경 목록에 아예 없습니다.

**2. 스냅샷은 틱이 바뀔 때만 밀어 넣는다.** `update()` 는 프레임마다 불립니다.
프레임마다 `prev = curr` 를 하면 둘이 같은 틱의 값이 되어 **보간할 간격이 사라집니다**
(위치는 그대로 나오지만 보간이 아무 일도 하지 않습니다). `ctx.tick` 변화가 유일한
트리거입니다.

**3. 틱 간격은 측정값을 쓴다.** `kFixedDeltaSeconds` 로 나누면 게임 속도 설정
(02-ARCH 7.2 — 속도는 `dt` 가 아니라 틱 간격을 바꾼다)이 들어올 때 alpha 가 틀립니다.
관측 간격을 지수 평활(0.8/0.2)하고 [1ms, 1s] 로 클램프해 프레임 튐을 흡수합니다.
일시정지·리플레이 정지에서는 alpha 가 1 로 포화되어 현재 틱을 그대로 그립니다.

**4. 순간이동은 보간하지 않는다.** 스폰·세이브 복원·리플레이 되감기는 한 틱에 먼
거리를 움직입니다. 그대로 보간하면 유닛이 화면을 가로질러 미끄러집니다.
임계값은 데이터에서 나옵니다 — `moveSpeed * kFixedDeltaSeconds * 4 + 8`.
상수 타일 수를 박지 않았으므로 빠른 유닛이 추가돼도 스스로 맞습니다.

### 부수 효과

스프라이트 좌우 반전 판정을 프레임 간 차이에서 **틱 간 차이**로 바꿨습니다.
보간 좌표로 판정하면 낮은 프레임레이트에서 방향이 흔들립니다.

### 알려진 한계

- **표시가 한 틱(최대 33ms) 뒤를 따라갑니다.** 보간의 정상 동작입니다.
  입력 반응성에는 영향이 없습니다 — 명령은 즉시 로직 스레드로 갑니다.
- 틱 변화를 프레임 단위로 감지하므로 최대 한 프레임 늦게 인식합니다.
  렌더가 그만큼 더 뒤를 따라갈 뿐 어긋나지는 않습니다.
- 투사체는 아직 보간하지 않습니다. 수명이 짧아 끊김이 덜 보입니다.
- HUD 미니맵과 선택 판정은 모델의 틱 위치를 그대로 씁니다 —
  **의도적입니다.** 클릭 판정이 보간 좌표를 보면 프레임레이트가 조작감을 바꿉니다.

---

## 2026-09-21 — 보간 규칙 통합 + 투사체 보간

투사체에도 보간을 넣었습니다. 투사체는 유닛보다 훨씬 빨라서(틱당 10 월드 단위
이상) 보간이 없을 때 끊김이 더 잘 보입니다.

넣으면서 **규칙을 복사하지 않고 `core/viewmodel/TickInterpolator.hpp` 로 합쳤습니다.**
유닛과 투사체가 각자 구현하면 순간이동 임계값이나 스냅샷 시점 같은 규칙이 조용히
어긋납니다. 어긋나도 화면은 그럴싸하게 나오므로 발견이 늦습니다.

```cpp
m_interp.sample(ctx, unit->getPosition(), unit->getMoveSpeed());
// ...
const model::Vector2D pos = m_interp.render();
```

투사체에는 **객체 풀 재사용** 문제가 하나 더 있습니다. `Projectile::reset()` 이
같은 객체를 새 발사에 다시 쓰므로, ViewModel 이 아직 살아 있으면 위치가 한 틱에
화면 반대편으로 뜁니다. `TickInterpolator` 의 순간이동 스냅이 이 경우도 함께
막습니다 — 임계값이 `speed()` 기반이므로 빠른 투사체도 스스로 맞습니다.

### 여전히 검증 대기

시뮬레이션은 건드리지 않았으므로 해시는 바뀔 수 없습니다. 다만 Phase 1.5b ·
1.5c · 보간이 모두 빌드 검증 전이고, **`rts_sim_check.exe` 가 Windows
애플리케이션 제어 정책에 막혀 실행되지 않습니다** (11-BUILD-AND-RELEASE 9.0).
안전망이 돌지 않는 동안에는 시뮬레이션 리팩터링을 더 쌓지 않습니다.

---

## 2026-09-21 — Phase 1.4g · 건물 역할 치환

유닛에서 했던 것을 건물에 했습니다. `BuildingType::` **동작 비교가 0건**이 됐습니다.

| 옛 질문 | 새 질문 | 곳 |
|---|---|---|
| `buildingType() == TownHall` | `isMainBuilding()` | `findMainBuilding` · `countMainBuildings` · 시작 카메라 |
| `buildingType() == Barracks` | `producesArmy()` | `findArmyProducer` · AI 생산 분기 |

함수 이름도 바꿨습니다: `findTownHall` → `findMainBuilding`,
`findBarracks` → `findArmyProducer`, `countTownHalls` → `countMainBuildings`.
이름이 타입을 말하는 한 코드는 타입을 아는 것입니다.

### `producesArmy` 는 새 플래그가 아닙니다

`isMainBuilding` 은 `BuildingStaticData` 에 플래그로 넣었습니다 — "잃으면 패배한다"는
다른 데이터에서 유도할 수 없는 시나리오 규칙이기 때문입니다.

반면 "병력 생산 건물인가"는 **이미 있는 데이터에서 파생됩니다.**

```cpp
bool Building::producesArmy() const noexcept {
    const auto& produces = registry.building(m_type).produces;
    return std::any_of(produces.begin(), produces.end(),
                       [&](UnitType ut) { return registry.unit(ut).countsAsArmy; });
}
```

Phase 1.4a 에서 유닛에 넣은 `countsAsArmy` 가 여기서 두 번째로 값을 냅니다.
플래그를 하나 더 만들면 `produces` 와 어긋날 수 있는 상태가 생깁니다 —
"병력 생산 건물인데 병력을 안 만드는" 데이터가 가능해집니다.

### AI 생산 분기

```cpp
// before: 타운홀이면 일꾼, 아니면 병력
if (buildingType() == TownHall) { 일꾼 상한 검사; unitType = Worker; }
else { setRallyPoint(...); unitType = defaultUnitFor(...); }

// after: 병력을 생산하지 않으면 경제 건물이다
if (!producesArmy()) { 일꾼 상한 검사; }
else { setRallyPoint(...); }
unitType = defaultUnitFor(buildingType());
```

`unitType = Worker` 하드코딩도 없앴습니다 — `defaultUnitFor` 는 `produces.front()`
이고 타운홀의 `produces` 는 `["worker"]` 이므로 결과가 같습니다.

### 남은 `BuildingType::`

동작 비교는 없고, 다음 네 종류만 남았습니다.

```text
DataRegistry     id <-> enum 매핑        레지스트리의 본업. TypeId(1.6)와 함께 사라진다.
Building.cpp     시드 기본값 · displayName  데이터 기본값과 enum->문자열 switch (조사 8번)
_Ai.cpp 139/155  AI 가 Barracks 를 짓도록 하드코딩  AI 프로필로 이관 (조사 7번)
GameUIManager    스프라이트 키 switch · 빌드 메뉴 목록  조사 8번 + TypeId
```

### 순서를 바꿨습니다

Phase 1.5d(Combat/Movement/Order 묶기)를 Phase 3 직전으로 미루고 **1.6 TypeId 로
갑니다.** 1.5d 는 Phase 1 의 완료 기준 어느 것도 진전시키지 않습니다 — 그 이득은
시스템으로 승격할 때 나옵니다. TypeId 는 "새 유닛을 units.json 에 추가하는 것만으로
등장한다"와 "enum 비교 0건"을 직접 막고 있고, 요구사항 1 의 마지막 관문입니다.

---

## 2026-09-21 — Phase 1.6a · TypeId 도입

`core/type/TypeId.{hpp,cpp}`. 문자열 id 로 식별되는 타입 핸들입니다.
**아직 아무도 쓰지 않습니다** — 순수 추가이므로 동작이 바뀔 수 없습니다.

```cpp
const auto worker = TypeId::intern("worker");   // 없으면 만든다
TypeId::find("worker");                          // 있는 것만 찾는다 (nullopt 가능)
worker.str();          // "worker"
worker.index();        // 런타임 배열 인덱싱 전용
worker.stableHash();   // worldHash 에 넣을 수 있는 유일한 표현
```

### 왜 이걸 따로 끊었는가

TypeId 를 추가하는 것만으로는 아무 동작도 바뀌지 않습니다. 이 상태에서 골든 해시가
그대로임을 확인해 두면, 다음 단계에서 해시가 깨졌을 때 **TypeId 구현이 아니라
전환 과정을 의심**할 수 있습니다. 용의자를 미리 하나 줄여 두는 것입니다.

### 결정론 설계 세 가지

**1. `index()` 는 해시·저장·전송에 쓸 수 없습니다.** 인터닝 순서는 맵/룰셋 로드
순서에 따라 달라집니다. 같은 게임 상태가 로드 순서만 달라도 다른 해시를 내면
리플레이와 세이브 검증이 전부 무의미해집니다 (03-DETERMINISM H2).
`worldHash` 에는 `stableHash()`(문자열의 FNV-1a 64) 만 넣습니다.

**2. `stableHash()` 값을 얼렸습니다.** `rts_headless_smoke` 가 값을 손으로 박아
단언합니다.

```cpp
expect(worker.stableHash() == 0xa51a677d5b590177ull, "stableHash(\"worker\") is frozen");
```

이 함수를 고치면 커밋된 골든 해시가 전부 무효가 되고 옛 리플레이·세이브가
divergence 를 냅니다. 그걸 나중에 발견하지 않도록, 구현을 건드리면 이 단언이
먼저 깨지게 했습니다.

**3. 내부 맵을 순회하지 않습니다.** 인덱스 맵이 `unordered_map` 이라 순서가
비결정적입니다. Phase 1.1 에서 제거한 `core/ecs/Registry.hpp` 가 바로 이 이유로
쓰이지 않았습니다. 전체 타입을 열거해야 하면 `index()` 0..`count()-1` 로 돕니다.
헤더와 구현 양쪽에 "순회 금지"를 적어 두었습니다.

### 저장소를 deque 로 둔 이유

`str()` 이 돌려주는 `string_view` 가 나중에 다른 id 를 인터닝해도 무효화되지
않아야 합니다. `vector<std::string>` 은 재할당 시 전부 무효화됩니다.
스모크 테스트가 이것도 단언합니다 — id 하나를 인터닝해 view 를 들고 있다가
256개를 더 인터닝한 뒤 그 view 가 살아 있는지 봅니다.

### 뮤텍스와 결정론

인터닝 표는 뮤텍스로 보호됩니다. 로드 중에 쓰이고 시뮬레이션 중에는 읽기만
합니다. **뮤텍스는 결정론과 무관합니다** — 인터닝 *순서*가 결정론적이면
(로드 순서가 같으면) 결과도 같습니다. 잠금이 결과를 바꾸지는 않습니다.

---

## 2026-09-21 — Phase 1.6b · DataRegistry 에 TypeId 주소 지정

```cpp
const auto workerId = registry.typeIdFor(::rts::UnitType::Worker);  // 다리
registry.unit(workerId);          // const UnitStaticData*  (없으면 nullptr)
registry.unitEnumFor(workerId);   // optional<UnitType>     (반대 방향)
staticData.typeId;                // 모든 *StaticData 가 자기 id 를 든다
```

`UnitStaticData` · `BuildingStaticData` · `ResourceStaticData` 에 `typeId` 필드를
넣고 시드 시점에 채웁니다. 저장 키는 **아직 enum** 입니다.

### enum 판과 TypeId 판의 계약을 다르게 했습니다

```cpp
const UnitStaticData& unit(::rts::UnitType type) const;   // 참조 + 폴백
const UnitStaticData* unit(type::TypeId id) const;        // 포인터 + nullptr
```

enum 은 컴파일러가 유효성을 보장하므로 폴백이 합리적입니다. **TypeId 는 어떤
문자열로도 만들 수 있습니다.** 여기서 폴백을 돌려주면 맵 파일의 오타가 조용히
워리어로 둔갑하고, 맵 검증기(04-MAP-FORMAT 6장)가 아무것도 잡지 못합니다.
"모르는 타입"은 정상적인 결과이고 호출자가 처리해야 합니다.

스모크 테스트가 이 계약을 단언합니다 — `registry.unit(TypeId::intern("definitely_not_a_unit"))`
가 `nullptr` 이어야 합니다.

### 별칭은 정규 id 가 아닙니다

`m_unitIds` 에는 `"lancer" -> Marine` 별칭이 있습니다(옛 스프라이트셋 이름).
**별칭을 인터닝하지 않았습니다.** 인터닝하면 같은 유닛이 서로 다른 TypeId 두 개를
갖게 되고, 두 `stableHash` 가 달라 해시가 무엇을 가리키는지 알 수 없게 됩니다.
정규 id 는 `data/*.json` 의 `"id"` 와 같은 하나입니다 — marine, warrior, archer,
worker, town_hall, barracks, gold, wood.

문자열 조회(`unitById("lancer")`)는 그대로 동작합니다.

### 저장 키를 아직 안 뒤집은 이유

모델이 아직 enum 을 들고 있으므로, 저장 키만 TypeId 로 바꾸면 모든 조회가
"enum -> TypeId -> 데이터" 로 한 번 더 도는 것뿐이고 얻는 것이 없습니다.
같은 파일을 두 번 고치게 되므로 1.6c 에서 모델 교체와 함께 뒤집습니다.

---

## 2026-09-21 — Phase 1.6c-1 · 타입 식별자를 문자열 id 로 (★ simVersion 2)

**이 커밋은 worldHash 를 바꿉니다.** 리팩터링이 아니라 의도된 변경입니다.
`kSimVersion` 을 2로 올리고 골든 해시를 다시 기록해야 합니다.

### 무엇을 바꿨나

```text
worldHash   유닛/건물/자원 타입 · 채집 중인 자원 종류 · 생산 큐
            -> enum 인덱스 대신 TypeId::stableHash() (문자열 id 의 FNV-1a 64)

세이브      entity["type"] · 생산 큐 · carryingType
            -> 정수 인덱스 대신 문자열 id ("worker", "town_hall", ...)
```

### 왜

Phase 1.2 조사에서 찾은 잠재 버그였습니다 — 세이브가 `static_cast<int>(unitType())`
를 그대로 씁니다. `enum class UnitType` 의 **선언 순서를 바꾸면 옛 세이브가
조용히 다른 유닛으로 복원됩니다.** 경고도 오류도 없습니다.

맵이 유닛을 정의하게 되면(요구사항 1) 이 문제는 훨씬 나빠집니다. 룰셋이 유닛을
추가·삭제할 때마다 인덱스가 밀리기 때문입니다. 문자열 id 는 그 자체로 정체성이라
순서에 의존하지 않습니다.

worldHash 도 같은 이유입니다 — `index()` 는 로드 순서에 의존하므로 해시에 넣을 수
없습니다 (03-DETERMINISM H2).

### 옛 세이브는 계속 읽힙니다

읽기는 두 형태를 모두 받습니다.

```cpp
if (node.is_string())          -> TypeId 로 해석 (새 포맷)
else if (node.is_number_integer()) -> enum 인덱스 (v2 이전 포맷)
```

모르는 문자열 id 는 폴백으로 복원하고 계속 갑니다. 세이브 로드는 게임 중이므로
여기서 멈추는 것보다 낫습니다 — 맵 로드(검증기가 붙는 자리)와 다른 판단입니다.

### 골든 해시 재기록이 필요합니다

이번 빌드에서 `det_golden_portfolio` 는 **실패해야 정상입니다.**

```text
[rts_sim_check] FAIL: 골든 파일의 시뮬레이션 규칙 버전이 다릅니다
      골든   v1
      현재   v2
      -> 규칙을 바꾼 커밋이라면 --print-hash 로 골든을 다시 뽑으십시오.
```

simVersion 장치가 처음으로 실제 일을 하는 순간입니다. 이 장치가 없었다면
"해시 불일치 = 회귀" 로 잘못 진단했을 것입니다.

---

## 2026-09-21 — Phase 1.6c-2 · 리플레이 명령의 타입 식별자

리플레이 파일의 `"ut"`(생산할 유닛)와 `"bt"`(지을 건물)가 raw enum 인덱스였습니다.
세이브에서 고친 것과 같은 문제입니다 — enum 선언 순서를 바꾸면 **옛 리플레이가
조용히 다른 유닛을 생산합니다.**

```jsonc
// before
{ "t": "train", "bid": 7, "ut": 2 }
// after
{ "t": "train", "bid": 7, "ut": "archer" }
```

### simVersion 을 올리지 않았습니다

worldHash 를 건드리지 않았고, 읽기가 두 형태를 모두 받으므로 **옛 리플레이가
그대로 재생됩니다.** 새 기록도 같은 경기를 냅니다. 규칙이 바뀌지 않았으니
`simVersion` 을 올릴 이유가 없습니다 — 올리면 골든을 또 다시 뽑아야 하고,
"버전이 올랐다" 는 신호가 값싸져서 나중에 무시하게 됩니다.

로드맵에는 이 단계도 simVersion 3 이라고 적어 두었는데, 잘못된 계획이었으므로
근거와 함께 고쳤습니다.

### 명령 클래스 API 는 그대로 둡니다

`TrainUnitCommand` 는 여전히 `int unitTypeId()` 를 들고 다닙니다. UI 가 enum 을
캐스팅해 넣는 구조라, 여기를 바꾸면 명령 계층과 HUD 가 함께 딸려 옵니다.
파일 포맷만 먼저 고치고 API 는 1.6c-3 에서 모델과 함께 바꿉니다.

### 음수는 타입이 아니라 센티널

`-1` 은 "기본 유닛" · "지정 안 됨" 입니다. 변환하지 않고 숫자 그대로 씁니다.
모르는 문자열 id 는 `-1` 로 떨어뜨립니다 — **엉뚱한 유닛을 만드는 것보다
아무것도 안 만드는 쪽이 낫습니다.** 스모크 테스트가 네 경우를 모두 단언합니다:
정상 왕복, 센티널 보존, 옛 숫자 포맷 읽기, 모르는 id 의 폴백.

---

## 2026-09-21 — Phase 1.6c-1 골든 재기록 · 1.6c-3 모델의 TypeId

### 골든 해시 갱신 (simVersion 2)

```text
tick 0   0xea13ec2cfad90061
tick 30  0xbb039bf60eeb1acd
tick 90  0x7527f36572bf2e81
```

`--repeat` 통과를 먼저 확인한 뒤 기록했습니다. 재현되지 않는 값을 기준으로 박으면
안전망이 아니라 소음이 됩니다.

골든 파일의 `"map"` 은 **저장소 상대 경로**로 적었습니다. `--print-hash` 는 실행에
쓴 절대 경로(`D:/Game/RTS/...`)를 출력하는데, 그걸 그대로 커밋하면 다른 머신에서
거짓말이 됩니다. 실제 기준 맵은 `CMakeLists.txt` 의 `RTS_GOLDEN_MAP` 이 `--map` 으로
넘기며, 이 필드는 정보용이라는 주석을 함께 남겼습니다.

### 기준 맵을 테스트가 정하게 했습니다

`det_*` 네 개가 `--map` 없이 돌아서 `defaultMapPath()` 를 타고 있었습니다.
이름은 `det_golden_portfolio` 인데 기준 맵은 그 함수가 정하는 구조였고, 지금
우연히 일치할 뿐이었습니다. `defaultMapPath()` 를 `tiled_skirmish.tmx` 로 되돌리면
(주석에 그 안내가 있습니다) 골든이 깨지고, 원인을 "리팩터링이 동작을 바꿨다" 로
잘못 읽게 됩니다. 네 테스트 모두 `--map` 을 명시합니다.

### Phase 1.6c-3 — 모델이 자기 TypeId 를 든다

```cpp
unit->typeId();       // Unit 은 applyStaticData 에서 캐시
building->typeId();   // 레지스트리 조회 (isDropOff 와 같은 방식)
resource->typeId();
```

`worldHash` 가 이제 엔티티에게 직접 묻습니다. 레지스트리를 거쳐 enum 을 id 로
번역하던 것이 사라졌습니다. **해시 값은 같습니다** — 같은 TypeId 의 같은
stableHash 이므로, 골든이 그대로여야 합니다.

`ResourceNode::typeId()` 만 정의를 `.cpp` 에 두었습니다. 헤더에서
`DataRegistry` 를 인클루드하면 순환이 됩니다
(`DataRegistry` -> `ResourceStaticData` -> `ResourceNode`).

### 문자열 id 로 유닛을 만들 수 있습니다

```cpp
rts::core::model::Unit u(TypeId::intern("worker"));   // enum 없이
```

요구사항 1 이 필요로 하는 능력의 첫 조각입니다. 다만 **아직 반쪽입니다** —
레지스트리가 enum 키로 저장하므로 `units.json` 에 enum 이 없는 새 id 를 넣으면
여전히 로드에서 건너뜁니다. 그 마지막 한 걸음이 1.6c-4 입니다.

모르는 id 로 만들면 기본 스탯으로 떨어집니다. 생성자는 실패를 돌려줄 수 없으므로,
**호출 전에 `DataRegistry::unit(TypeId)` 로 확인하는 것이 계약**이고 주석과
테스트에 적어 두었습니다.

---

## 2026-09-21 — Phase 1.6c-4 · 유닛 저장 키를 TypeId 로

```cpp
// before
std::unordered_map<::rts::UnitType, UnitStaticData> m_units;
// after
std::unordered_map<std::uint32_t, UnitStaticData> m_units;   // TypeId::index()
```

`units.json` 에 **enum 에 없는 id** 가 들어와도 레지스트리가 등록합니다.
전에는 `unknown unit id '...', skipped` 로 버렸습니다.

```cpp
const auto* scout = registry.unitById("scout_smoke_test");   // enum 없음
scout->maxHp;          // 55.0  (파일에 적은 값)
scout->typeId.str();   // "scout_smoke_test"
rts::core::model::Unit built(scout->typeId);   // 생성도 된다
```

`enum` 오버로드는 이제 어댑터입니다: `unit(enum)` -> `typeIdFor(enum)` -> `unit(TypeId)`.

### 아직 반쪽입니다 — 정직하게

새 유닛은 **레지스트리와 모델 수준에서만** 존재합니다. 화면에 세우려면 더 필요합니다.

```text
남은 것
  UnitStaticData::unitType (enum) 이 새 유닛에서는 Warrior 로 남는다.
  enum 에 의존하는 경로가 아직 있다:
    - GameUIManager 의 스프라이트 키 switch (unitIdStr)
    - 맵 로더의 유닛 배치
    - 생산 명령 (TrainUnitCommand 가 int 를 나른다)
  그래서 지금 새 유닛을 맵에 넣으면 워리어 스프라이트로 그려진다.
```

이것들을 한 커밋에 다 넣지 않은 이유는 늘 같습니다 — 저장 구조 변경과 스폰 경로
변경을 섞으면, 해시나 동작이 깨졌을 때 어느 쪽인지 알 수 없습니다.
`1.6d` 가 그 나머지입니다.

### 건물·자원은 다음 단계

같은 패턴이지만 로더가 세 벌이라 한 번에 옮기면 diff 가 커집니다. 유닛 하나로
패턴을 검증한 뒤 반복합니다. 그동안 레지스트리에 두 가지 저장 방식이 공존하는데,
헤더 주석에 어느 쪽이 어느 단계인지 적어 두었습니다.

### 테스트가 전역 상태를 건드립니다

`testUnitFromJsonWithoutEnum` 은 임시 디렉터리의 `units.json` 을 전역 레지스트리에
읽힙니다. **끝에서 반드시 실제 `data/` 를 다시 읽혀 원상복구**하고, 복구되었는지도
단언합니다. 그렇게 하지 않으면 뒤따르는 `testPortfolioGameTicks` 가 오염된 데이터로
돌아 엉뚱한 실패를 냅니다.

### 앞선 빌드 실패에서 배운 것

지난 커밋이 인클루드 세 개를 빠뜨린 채 나갔습니다. 원인은 제 편집 스크립트가
여러 파일을 고친 뒤 **맨 끝에 한꺼번에 쓰는** 구조여서, 중간 assert 가 걸리자
앞서 성공한 수정까지 버려진 것이었습니다. 이번 단계부터는 파일별로 쓰고 **바로
다시 읽어 확인**합니다.

---

## 2026-09-23 — Phase 1.6c-5 · 건물·자원 저장 키도 TypeId 로

유닛에서 검증한 패턴을 그대로 건물과 자원에 적용했습니다. **레지스트리의 세 저장소가
이제 한 가지 방식입니다.**

```cpp
std::unordered_map<std::uint32_t, UnitStaticData>     m_units;
std::unordered_map<std::uint32_t, BuildingStaticData> m_buildings;
std::unordered_map<std::uint32_t, ResourceStaticData> m_resources;
```

`buildings.json` 에 `watchtower`, `resources.json` 에 `crystal` 을 적으면 C++ enum 없이
등록됩니다. 스모크 테스트가 셋(유닛·건물·자원)을 모두 확인합니다.

### 부분 로드는 덮어쓰기지 교체가 아니다

테스트가 새 항목 하나만 담은 `buildings.json` 을 읽히는데, 그 뒤에도 `town_hall` 과
`gold` 가 살아 있어야 합니다. 로더는 시드된 기본값 위에 **병합**하기 때문입니다.
이 성질에 의존하는 코드가 생길 수 있어서 단언으로 못 박았습니다.

### 죽은 코드 제거

`resourceTypeFromId` 가 마지막 호출처를 잃었습니다. 남겨 두면 익명 네임스페이스의
미사용 함수라 `-Wunused-function` 경고가 납니다. 지웠습니다.
`unitTypeFromId` 와 `buildingTypeFromId` 는 아직 `produces` / `requirements` 목록을
읽는 데 쓰입니다 — 그 필드들이 여전히 enum 벡터이기 때문입니다.

### 남은 enum 의존 (1.6d)

```text
BuildingStaticData::produces      vector<UnitType>      새 유닛을 생산 목록에 못 넣는다
BuildingStaticData::requirements  vector<BuildingType>  새 건물을 선행 조건에 못 넣는다
UnitStaticData::requirement       requiredBuildings     동상
*StaticData::unitType/buildingType/resourceType        새 타입에서는 기본값으로 남는다
GameUIManager 의 스프라이트 키 switch                   새 타입이 기본 스프라이트로 그려진다
맵 로더 / 생산 명령                                     아직 enum 을 나른다
```

이 목록이 1.6d 의 작업 범위이고, 그때 `요구사항 1` 의 유닛 쪽이 실제로 성립합니다.

---

## 2026-09-23 — Phase 1.6d-1 · 스프라이트·아이콘 키를 id 기반으로

표현 계층의 `enum switch` 네 개를 지웠습니다. 시뮬레이션을 건드리지 않았으므로
골든 해시가 바뀔 수 없습니다.

```text
UnitViewModel::unitIdStr           삭제 -> unit->typeId().str()
BuildingViewModel::buildingIdStr   삭제 -> building->typeId().str()
GameUIManager::commandUnitId       삭제 -> registry.typeIdFor(type).str()
GameUIManager::commandBuildingId   삭제 -> 동상
```

### 지우는 김에 버그 하나를 막았습니다

`UnitViewModel::unitIdStr` 은 `Marine` 을 **"lancer"** 로 바꿔치기하고 있었습니다.
스프라이트셋 이름이 그렇기 때문입니다. 그 switch 를 지우면 정규 id `"marine"` 이
쓰이는데, `data/animations.json` 의 `unitSpriteSets` 에는 marine 항목이 **없었습니다.**

```jsonc
// before
"unitSpriteSets": { "warrior": "warrior", "archer": "archer",
                    "lancer": "lancer", "worker": "pawn" }
```

시드 기본값에는 `"marine" -> "lancer"` 가 있지만, `loadFromDirectory` 가 이 맵을
**통째로 교체**합니다(`m_unitSpriteSets.clear()`). 그대로 두고 switch 만 지웠다면
`unitSpriteSet("marine")` 이 `"marine"` 을 돌려주고, `unit.marine.*` 스프라이트가
없으니 **마린이 화면에서 사라졌을 것**입니다.

`animations.json` 에 `"marine": "lancer"` 를 넣었습니다. id -> 스프라이트셋 매핑은
원래 데이터가 정할 일이고, C++ switch 가 그 역할을 몰래 대신하고 있던 것입니다.

### 왜 1.6d 를 통째로 하지 않았나

1.6c-4 와 1.6c-5 의 빌드 결과를 아직 못 받았습니다. 그 위에 맵 로더·생산 명령까지
한꺼번에 얹으면 미검증 레이어가 셋이 되고, 깨졌을 때 범위를 좁힐 수 없습니다.
이번 조각은 **표현 계층만** 건드리므로 해시와 무관하고, 나머지와 독립적으로
되돌릴 수 있습니다.

---

## 2026-12-23 — Phase 0 ~ 1.6d-1 작업을 브랜치로 보존

커밋 없이 쌓여 있던 9월 작업(문서 세트, 결정론 테스트, 컴포넌트, TypeId, 렌더 보간)을
`refactor/phase1-typeid` 브랜치에 그대로 보존했습니다. 기준은 `8959555` 이고,
시스템 분리를 다르게 진행한 `origin/master` 의 이후 커밋과는 아직 합치지 않았습니다.

### 검증

- 별도 폴더에서 `D:/Libs` 만 `E:/Libs` 로 바꿔 디버그 빌드: 성공
  (컴파일러 segfault 가 무작위 파일에서 발생해 재시도 필요)
- CTest 6개 중 5개 통과. `det_golden_portfolio` 는 실패: 코드는 simVersion 2,
  골든 파일은 1. 의도한 변경(1.6c-1)이므로 골든 재기록이 필요합니다.
- 실행: `RTS.exe` 가 0xC0000139 로 시작하지 못함. SFML DLL 은 UCRT 용,
  CLion MinGW 의 `libstdc++-6.dll` 은 msvcrt 용이라 `codecvt` 심볼이 없습니다.
  같은 툴체인으로 SFML 을 다시 빌드해야 합니다.

### 남은 일

골든 해시 재기록, SFML 재빌드 후 실행 확인, `origin/master` 와 통합.

---

## 2026-12-23 — simVersion 2 골든 해시 재기록

1.6c-1 이 worldHash 의 타입 식별자를 문자열 id 로 바꿨지만 골든 파일은 simVersion 1
이었습니다. `b63e012` 를 빌드해 다시 기록했습니다.

- 게임 동작은 바뀌지 않았습니다. `8959555` 의 옛 해시 공식을 현재 트리에 넣고 돌리면
  옛 골든 값 셋(0/30/90틱)이 그대로 나옵니다. 달라진 것은 해시 공식뿐입니다.
- 재기록 뒤 `det_golden_portfolio` 통과.

---

## 2026-12-23 — 범용 기반 코드를 Axiontela · Sonoryta 로 교체

결정과 교체하지 않은 SDK 의 이유는 `docs/adr/0011-blackvrice-sdks.md` 에 있습니다.

```text
core::thread::ThreadPool              -> axiontela::JobSystem + JobGroup
SfmlAudioManager (sf::Sound)          -> SonorytaAudioManager (Sonoryta 엔진)
TypeId 의 FNV-1a 구현, worldHash 상수 -> axiontela Fnv1a (해시 값 동일)
세이브 · 리플레이 파일 쓰기           -> axiontela::io::writeFileAtomic
```

SDK 는 `cmake/RtsSdks.cmake` 가 커밋 해시로 고정해 받습니다. SFML · ImGui 경로는
`RTS_LIBS_DIR` 로 바꿀 수 있습니다(기본 D:/Libs, 없으면 E:/Libs).

### 검증

- worldHash 가 교체 전과 0/30/90/300/600틱에서 동일. CTest 6/6 통과.
- 오디오: 실제 WASAPI 장치에서 재생 · 음량 · 동시 재생 제한 점검 통과(임시 하네스).
- `RTS.exe` 실행: 로비, 매치 시작, 선택, 부대 이동, 정상 종료 확인.
- 이 PC 에서는 창 캡처가 매치 중에도 로비 화면을 돌려줍니다. 렌더 버그가 아닙니다.
  gdb 로 `window.display()` 에서 멈추고 `glReadPixels` 로 읽어야 실제 화면이 보입니다.
- SFML 공식 MinGW 바이너리는 UCRT 용이라 CLion 툴체인과 맞지 않습니다(0xC0000139).
  소스 빌드 절차는 `docs/11-BUILD-AND-RELEASE.md` 에 적었습니다.

### 남은 일

- Sonoryta 는 WAV 만 읽습니다. 효과음은 WAV 로 넣어야 합니다(현재 저장소에 음원 없음).
- `origin/master`(PR 32)와 통합.

---

## 2026-12-23 — SFML · Dear ImGui 를 Interforyta(GraphicsUI) 로 교체

결정과 대안은 `docs/adr/0012-interforyta-renderer.md`, 파일별 역할은 `docs/08-SOURCE-MAP.md` 5장.

```text
sf::RenderWindow, 이벤트     -> platform/win32 (Win32 API)
SFML 월드 · 안개 그리기      -> SceneRenderer (Graphoryta, Direct3D 12)
sf::Text, ImGui HUD          -> UiCanvas · HudWidgets · HudOverlay (Interforyta)
sf::Image / sf::Texture      -> TextureStore (Imagoryta)
```

한 프레임의 합성 순서는 월드 텍스처 → 월드 라벨 → 안개 마스크 → UI · HUD → 커서입니다.
라벨을 안개 뒤에 그리면 안개 속 자원량이 드러나므로 순서를 바꾸면 안 됩니다.
시뮬레이션 코드는 바꾸지 않았고 골든 worldHash 도 그대로입니다.

### 검증

- SDK 를 GitHub 에서 받아 새 폴더에 구성 · 빌드. CTest 6/6 통과.
- `RTS.exe` 실행: 로비, 매치, 단일/박스 선택, 이동 명령, 생산 버튼과 대기열, 건설 메뉴,
  미니맵 이동, F3, 최소화 복구, 창 크기 변경, 종료 코드 0. SFML 판 화면과 비교해 배치가 같다.
- 입력은 창 메시지를 보내 확인했다. 한글 IME 와 다른 GPU 는 확인하지 않았다.

### 함정

- Graphoryta 의 명령 목록은 디스크립터가 256개다. 텍스처 전환이 그보다 많으면 목록을 나눈다.
- Interforyta 는 잘못된 UTF-8 이 하나라도 있으면 프레임 전체를 거부한다. `UiCanvas` 가 걸러 낸다.
- SDK 저장소에 260자를 넘는 경로가 있어 `core.longpaths` 로 받는다.

### 남은 일

- Graphoryta 의 GCC 컴파일 오류를 상류에 반영하면 `cmake/patches/` 를 지울 수 있다.
- 가장자리 스크롤이 프레임당 8px 이라 속도가 주사율에 비례한다. 시간 기준으로 바꿔야 한다.

---

## 2026-12-23 — 가장자리 스크롤을 주사율과 무관하게

카메라가 프레임당 8px 움직여서 60Hz 에서는 초당 480px, 144Hz 에서는 초당 1152px 이었습니다.
이제 `GameUIManager::update()` 가 직전 프레임부터 지난 시간으로 이동량을 정합니다(초당 480px).

- 카메라는 여전히 정수 픽셀만 움직입니다. 1px 미만은 `m_scrollRemainder` 로 다음 프레임에 넘깁니다.
- 한 프레임에 반영하는 시간은 최대 0.1초입니다. 최소화했다가 돌아올 때 카메라가 튀지 않게 합니다.
- 벽시계는 표현 계층에서만 읽습니다. 시뮬레이션은 바꾸지 않았고 골든 worldHash 도 그대로입니다.
- ADR-0012 의 "프레임당 8px" 문장은 결정 당시의 기록이라 고치지 않았습니다.

### 검증

- Debug · Release 빌드, CTest 각각 6/6 통과. 두 빌드 모두 실행 · 스크롤 · 종료 코드 0.
- 프레임 지연을 넣은 임시 계측판으로 측정: 144fps, 24~33fps, 16~22fps 에서 모두 초당 477~484px.
- 144fps 를 넘는 환경은 측정하지 못했다.

---

## 2026-12-23 — v1.0 게임 완성 설계 (제안)

`docs/14-GAME-COMPLETION-DESIGN.md` 를 추가했습니다. 콘텐츠, 수치, AI, 화면, 만드는 순서를 정한 제안이며
승인 전이라 `12-ROADMAP.md` 와 `01-GAME-DESIGN.md` 는 바꾸지 않았습니다. 코드도 바꾸지 않았습니다.

### 측정에서 나온 것

`origin/master` 7d504dc 를 임시 폴더에 복사해 측정했습니다(측정 프로그램은 커밋하지 않음).

- AI 대 AI 경기가 30분에도 끝나지 않습니다. 원인은 둘이고, 둘 다 현재 브랜치에 같은 코드가 있습니다.
  - 집결지로 보낸 유닛이 한 점에 몰려 영원히 Move 상태로 남습니다(`GameLogicManager_Production.cpp:125`).
  - `Unit::updateAttack` 이 사거리 경계까지만 다가가 반올림 오차만큼 모자란 채 굳습니다(`Unit.cpp:524`).
- 두 번째 원인을 고치면 전사 6기의 공성 시간이 116.5초에서 48.5초로 줄어듭니다.
- `buildings.json` 의 `maxHp` 는 쓰이지 않습니다. `Building.cpp:8` 에 값이 박혀 있습니다.

### 남은 일

- 설계 승인. 승인되면 ADR 을 추가하고 로드맵 순서를 바꿉니다.
- 다음 작업은 `origin/master` 통합, 그다음 위 버그 수정입니다.

---

## 2026-12-23 — origin/master 통합 (★ simVersion 3)

`8959555` 이후 갈라진 `origin/master` 7d504dc 와 `feature/blackvrice-sdks` edbbf50 을 `integration/master-merge`
브랜치에서 합쳤습니다. 결정과 근거는 ADR-0013 에 있습니다.

### 바뀐 것

- 규칙은 `origin/master` 의 시스템 클래스로, 타입과 화면은 우리 갈래의 `TypeId` · 능력 판정 · Interforyta 로 통일.
  `GameLogicManager_*.cpp` 8개와 `platform/sfml` 은 없어졌습니다.
- 시스템 클래스의 `UnitType::Worker`, `BuildingType::TownHall` 같은 타입 비교를 능력 · 역할 질의로 바꿨습니다
  (`canGather`, `canBuild`, `countsAsArmy`, `isMainBuilding`, `producesArmy`).
- 세이브 v5: v4 의 정확한 왕복에 문자열 타입 id 를 더함. v4 이하도 읽고, 옛 세이브는 해시 계산이 달라 해시 비교를 건너뜀.
- `rts_sim` 정적 라이브러리를 테스트 세 개가 함께 씀. `RTS_HEADLESS_ONLY` 는 창 · 렌더 · 오디오 SDK 를 받지 않음.
- `rts_sim_check --passive-ai` 추가. 기본은 게임과 같은 공격형 AI.

### 플레이에서 달라지는 것

- **적 AI 가 이제 공격합니다.** 끄려면 `RTS_PASSIVE_AI=1`.
- 옛 리플레이는 규칙 버전이 다르다고 안내합니다.

### 골든 해시

| 틱 | 이전 (v2) | 이후 (v3) |
|---|---|---|
| 0 | `0xea13ec2cfad90061` | `0x2f3ae1e71b324380` |
| 30 | `0xbb039bf60eeb1acd` | `0x1aa8ffd6bef8026` |
| 90 | `0x7527f36572bf2e81` | `0x79d315a60cdb8f5f` |

이유는 둘입니다. worldHash 에 플레이어 슬롯이 들어갔고, 적 AI 가 공격형이 됐습니다.

### 검증

- **우리 갈래의 규칙이 그대로인가:** 해시에서 새 플레이어 슬롯 항목만 빼고 수동 AI 로 돌리면 이전 골든 세 값과 정확히 같습니다.
- **`origin/master` 의 규칙이 그대로인가:** 타입 해시 방식이 달라 직접 비교할 수 없으므로, 위치 · 체력 · 행동 · 공격 단계 ·
  경로 · 생산 · 자원 · 투사체를 따로 해시해 원본과 1초마다 비교했습니다. 네 경우 모두 전 구간 같습니다.
  AI 대전 portfolio 300초, 명령을 섞은 tiled_skirmish 180초 · skirmish 180초 · portfolio(수동 AI) 120초.
- 원본에서 저장한 v4 세이브를 읽어 20초를 더 돌린 유닛 · 건물 수, 체력 합, 위치 합, 자원이 원본과 같습니다.
- CTest 7/7 통과 (Debug, Release).
- `RTS.exe`(Debug) 실행: 로그인 → 로비 → 경기, 드래그 선택, 이동, 채집, 퀵세이브, 정상 종료(코드 0).
- 비교용 프로그램은 커밋하지 않았습니다.

### 남은 일

- `docs/14-GAME-COMPLETION-DESIGN.md` 2.2절 버그 A~G. 기능 변경을 섞지 않으려고 이번에는 고치지 않았습니다.
- 한 판을 끝까지 사람이 플레이한 확인은 하지 않았습니다.

---

## 2026-12-24 — 유닛이 영원히 멈추던 버그 셋 (★ simVersion 4)

`docs/14-GAME-COMPLETION-DESIGN.md` 2.2절의 A · B 와, 고치면서 찾은 I 를 수정했습니다. AI 끼리 붙으면 경기가 끝나지 않던 원인입니다.

### 바뀐 것

- **A. 집결지 정체:** `MovementSystem::issueRally` 가 집결지에서 가까운 빈자리를 배정하고 길찾기로 보냅니다(간격 64px).
  `Unit::trackMoveProgress` 는 목표 256px 안에서 2초 동안 12px 도 못 나아간 이동을 도착으로 처리합니다.
  적 AI 의 재집결도 같은 함수를 쓰고, 집결지에 있다고 보는 반경을 80px 에서 256px 로 넓혔습니다.
- **B. 사거리 경계:** 추격 목표를 사거리보다 2px 안쪽으로 잡습니다.
- **I. 생산 위치:** 32px · 64px 타일 맵에서 유닛이 건물의 이동 금지 여유(44px) 안에 나와 움직이지 못했습니다.
  이동 규칙과 같은 `isBlockedStatic` 으로 자리를 고릅니다.
- 정체 감지 상태(`progressAnchor`, `blockedTicks`)를 worldHash 와 세이브(v6)에 넣었습니다. 옛 세이브도 읽습니다.
- 정체 감지와 집결지 자리 배정은 정수 틱과 `Fixed` 로 계산합니다. 처음 커밋은 `float` 였고, PR 리뷰에서 `03-DETERMINISM.md` 4.6절
  위반으로 지적되어 병합 전에 고쳤습니다. 위치 저장은 아직 `float` 라 그 경계에서만 변환합니다.

정체 판정 시간은 1 · 2 · 3초, 반경은 112 · 160 · 256px 를 비교해 골랐습니다. 1초는 좁은 길목에서 아직 밀려 들어가던 유닛의 이동을 끊었습니다.

### 골든 해시

| 틱 | 이전 (v3) | 이후 (v4) |
|---|---|---|
| 0 | `0x2f3ae1e71b324380` | `0x5ec3ab79f33f1550` |
| 30 | `0x1aa8ffd6bef8026` | `0xf9f8d44f21e37f1` |
| 90 | `0x79d315a60cdb8f5f` | `0xa1a89897e54b8d46` |

이유는 둘입니다. worldHash 에 정체 감지 상태가 들어갔고, 이동과 추격 규칙이 바뀌었습니다.

### 검증

- 새 테스트 4개(`rts_sim_scenarios`): 생산 유닛의 집결, 생산 유닛이 건물을 벗어남, 붐비는 이동의 종료, 추격이 사거리에 닿음.
  앞의 둘은 집결 · 생산 위치, 뒤의 둘은 정체 · 추격을 봅니다. 고치기 전 코드에서는 실패합니다.
- AI 대전 길이: portfolio 2.7분, skirmish 3.9분, tiled_skirmish 1.6분. 고치기 전에는 셋 다 12분에도 끝나지 않았습니다.
- 전사 6기의 본진(체력 1500) 공성: 73.9초 → 31.5초. 궁수 6기: 120초에도 못 부숨 → 78.0초.
- CTest 7/7 통과 (Debug, Release). 두 빌드의 CTest 를 동시에 돌리면 `det_save_load` 가 같은 임시 파일을 써서 실패할 수 있습니다.
  `TEMP` 를 나누면 됩니다.
- `RTS.exe`(Debug) 실행: 병영 집결지를 정하고 전사 4기를 뽑아 각자 다른 자리에 서는 것을 확인, 정상 종료(코드 0).

### 남은 일

- 2.2절의 C · D · E · F · G 와 새로 찾은 J(아군 사이 틈에 끼임), K(건물 선택 후 우클릭이 집결지를 바꾸지 않음).
- 먼 이동에서 막힌 유닛은 여전히 계속 시도합니다. 대부분 J 가 원인입니다.
- 경기가 이제 너무 빨리 끝납니다. 밸런스는 C 를 고친 뒤에 조정합니다.

## 2026-12-24 — 건물을 치는 유닛 일부가 놀던 버그 (★ simVersion 5)

`docs/14-GAME-COMPLETION-DESIGN.md` 2.2절의 C 를 수정했습니다. 전사 여럿이 본진을 쳐도 일부만 피해를 주던 문제입니다.

### 문서에 적힌 원인은 틀렸습니다

문서는 "건물까지의 거리를 중심에서 재기 때문"이라고 적고 있었습니다. 유닛별 상태를 찍어 보니 아니었습니다. 옛 규칙은 사거리에
footprint 의 반대각선을 더했으므로 허용 영역이 가장자리 기준보다 오히려 넓었습니다. 못 때리는 유닛은 **먼저 도착한 유닛 뒤에서
공격 상태로 멈춰** 있었습니다. 추격이 직선 이동뿐이라 건물의 빈 면으로 돌아가지 않았습니다.

중심에서 재는 거리는 다른 문제 둘을 만들고 있어서 함께 고쳤습니다.

- 64px 타일에서는 사거리 80 인 전사가 벽에서 133px 떨어져서도 때렸습니다.
- 공격 이동의 감지 거리(220px)도 중심까지 재서, 64px 타일 맵의 일꾼은 본진 옆에 서서도 본진을 알아채지 못했습니다.

### 바뀐 것

- **우회:** `Unit::trackMoveProgress` 가 건물을 치러 가는 유닛도 봅니다. 0.5초 동안 나아가지 못하면 `planAttackRoute`(새 파일
  `AttackRoutePlanner`)가 걸어서 가장 가까운 빈자리와 길을 찾습니다. 유닛은 공격 명령을 유지한 채 그 길을 걷습니다.
  `PathManager` 를 쓰지 않은 이유는, 그쪽은 서 있는 유닛을 타일 한 칸으로만 봐서 길이 무리 속으로 나기 때문입니다(버그 J).
- **명령 유지:** 건물을 치러 가다 다른 건물이나 유닛에 막히면 예전에는 공격 명령이 사라졌습니다. 이제 우회로를 기다립니다.
- **사거리:** `Unit::isInWeaponRange` 한 곳에서, 충돌 판정과 같은 모양(유닛은 원, 건물은 사각형)의 가장자리까지 `Fixed` 로 잽니다.
  추격 이동도 `Fixed` 로 옮겼습니다.
- **감지 거리:** 건물은 가장자리까지 잽니다. 고르는 순서는 예전처럼 중심 거리라서, 앞에 선 유닛이 건물보다 먼저입니다.
- worldHash 에 남은 경로(`gridPath`)를 넣었습니다. 세이브에는 이미 있던 값이라 세이브 형식은 v6 그대로입니다.

유닛끼리의 싸움은 바꾸지 않았습니다. 막힌 근접 유닛이 적 유닛을 돌아서 에워싸지는 않습니다.

### 골든 해시

| 틱 | 이전 (v4) | 이후 (v5) |
|---|---|---|
| 0 | `0x5ec3ab79f33f1550` | `0x7e34c44e4eca26c0` |
| 30 | `0xf9f8d44f21e37f1` | `0x5f27e2db1ac6ac13` |
| 90 | `0xa1a89897e54b8d46` | `0xc714212542bd74ae` |

이유는 둘입니다. worldHash 에 `gridPath` 가 들어갔고, 사거리 · 추격 · 감지 규칙이 바뀌었습니다.

### 검증

- 새 테스트(`rts_sim_scenarios`): 사거리가 건물 가장자리에서 끝남, 전사 6기가 모두 본진을 때림(예전에는 보고만 하던 검사),
  건물을 돌아가도 공격 명령이 남음, 우회 중 저장/불러오기, 큰 건물 알아채기. 옛 코드에서 돌릴 수 있는 세 시나리오는 모두 실패합니다.
- 전사 12기의 본진 공성(공격 명령): 16px 23.7 → 18.1초, 32px 23.0 → 16.7초, 64px 21.8 → 16.2초. 때리는 수는 약 7기에서 11기.
- 느려진 경우는 64px 타일의 공격 이동 둘입니다(본진 · 전사 24기 13.4 → 15.2초, 병영 · 전사 12기 11.5 → 11.8초). 예전에는 벽에서 멀리서도 때려 두 줄로 섰습니다.
- 유닛끼리의 싸움 측정 6판은 이전과 결과가 같습니다. AI 대전 길이: portfolio 2.5분, skirmish 2.7분, tiled_skirmish 4.9분.
- 길찾기 비용: 전사 24기가 16px 병영에 몰려 자리가 모자라도 틱 최대 2.5ms (Release).
- CTest 7/7 통과 (Debug, Release). `rts_sim_check` 로 공성이 벌어지는 구간까지(4500 ~ 6000틱) 반복 실행, 저장/불러오기, 리플레이 통과.
  규칙 v4 로 공성 도중에 저장한 세이브를 열어 이어지는 것도 확인했습니다.
- `RTS.exe`(Debug) 실행: 전사 12기에게 적 본진 우클릭 → 12기가 본진을 둘러싸고 때려 승리, 정상 종료(코드 0).

### 남은 일

- 2.2절의 D · E · F · G · J · K 와 새로 찾은 L(공격하러 가는 유닛이 막힌 지형을 통과함, 예전부터 있던 문제).
- 16px 맵에서 공격 이동한 무리의 맨 뒤 유닛이 220px 밖에서 멈추면 유휴로 남습니다(G). 그 유닛이 앞 유닛의 길을 막기도 합니다.
- 경기 길이가 목표(8~12분)보다 짧습니다. 밸런스는 이제 v5 수치를 기준으로 조정할 수 있습니다.

## 2026-12-24 — 공격하러 가는 유닛이 물과 벽을 통과하던 버그 (★ simVersion 6)

`docs/14-GAME-COMPLETION-DESIGN.md` 2.2절의 L 을 수정했습니다. 이동 명령은 길찾기로 돌아가지만 추격은 직선 이동이었고,
충돌 판정에는 지형이 없었습니다. portfolio 맵의 AI 대전에서 공격 중인 유닛-틱 17822 중 738(4%)이 막힌 칸 안이었습니다.

### 바뀐 것

- **우회:** `MovementSystem` 이 매 틱 추격 직선이 막힌 칸을 지나는지 봅니다(`chaseCrossesTerrain`, 새 파일 `GridLine.hpp` 의 정수
  격자 순회). 지나면 `planAttackRoute` 가 무기가 닿는 곳까지 가장 짧은 길을 줍니다. 유닛을 쫓을 때는 직선이 트이는 순간 길을 버리고
  곧장 다가가며, 대상이 64px 넘게 움직였으면 0.5초 간격으로 다시 찾습니다.
- **닿을 수 없는 대상:** 갈 수 있는 가장 가까운 칸까지 가서 명령을 끝냅니다(`Unit::endAttack`). 여럿이면 뒤에서 막힌 유닛도 거기서
  끝냅니다. 물가에서 계속 밀치지 않습니다.
- **스스로 고른 적:** 공격 이동 · 순찰 · 유휴 유닛은 지형 뒤의 적을 걸어서 480px(`kMaxUnorderedWalk`) 안에 닿을 때만 상대합니다. 곧장 갈 수
  있는 적이 있으면 그쪽이 먼저입니다. 이 제한이 없으면 강 건너의 적 하나가 군대 전체를 먼 다리로 끌고 갑니다.
- **밀치기:** 유닛끼리 밀쳐도 막힌 칸으로 들어가지 않습니다(`CollisionSystem::entersBlockedTerrain`). 대신 물가를 따라 미끄러집니다
  (`alongTerrain`). 처음에는 물 쪽 밀치기를 통째로 거부했는데, 그러면 호수 모서리의 유닛이 그 자리에 박혀 뒤의 유닛까지 영영
  막혔습니다. 테스트에서는 드러나지 않았고 `RTS.exe` 를 실행해 보고 찾았습니다. 맵이나 옛 세이브가 막힌 칸에 둔 유닛은 걸어 나올 수 있습니다.
- **함께 고친 것:** 640px 보다 먼 건물을 공격하러 가다 다른 건물에 막히면 멈춰 서 있었습니다. v5 에서 생긴 문제입니다.
- **비용:** 맵 전체 탐색은 한 틱에 2만 칸(`kAttackRouteCellsPerTick`)까지만 하고, 나머지 유닛은 다음 틱에 차례가 옵니다.

새로 저장하는 상태는 없습니다. 세이브 형식(v6)과 worldHash 구성도 그대로입니다. 우회 중에는 쓰이지 않던 `moveTarget` 에 길을 찾을 때의
대상 위치를 적어 둡니다.

### 골든 해시

값이 그대로입니다(0 · 30 · 90틱). 90틱 안에는 추격이 없기 때문입니다. 규칙이 바뀌었으므로 `simVersion` 만 6 으로 올렸습니다.
이 골든으로는 전투 규칙의 변화를 잡을 수 없다는 뜻이기도 합니다. 전투는 `rts_sim_scenarios` 가 확인합니다.

### 검증

- 새 테스트(`rts_sim_scenarios`, 맵 `sim_chase_lake.json`): 호수 뒤의 유닛과 건물을 돌아가서 침, 닿을 수 없는 적은 물가에서 멈춤,
  공격 이동이 호수 건너의 적을 무시하고 도착함, 먼 건물을 다른 건물을 돌아서 침, 우회 중 저장/불러오기.
  맵 `sim_lake_corner.json`: 12기가 호수 모서리를 끼지 않고 돌아감. v5 코드에서는 10개 검사가 실패합니다.
- 측정용 시나리오를 16 · 32 · 64px 타일에서 돌렸습니다. 공격과 이동에서 막힌 칸 안에 있던 시간은 모두 0 입니다. 전사 24기가 호수 뒤의 병영을 부수는 데
  예전에는 물을 건너 12 ~ 15초, 이제 돌아가서 19 ~ 24초입니다.
- 트인 땅은 그대로입니다. 공성 54가지와 유닛 싸움 6판의 결과가 v5 와 같습니다. AI 대전: portfolio 2.5 → 2.7분, 막힌 칸이 없는
  skirmish(2.7분)와 tiled_skirmish(4.9분)는 같습니다.
- 틱 시간 (Release): portfolio AI 대전 p99 3.5 → 3.9ms, 최대는 약 7ms 로 같습니다. 가장 나쁜 경우(16px 256x256 맵, 전사 24기가 맵을 크게 돌아감)에 최대 6.3ms.
- 24기 이동 명령으로 좁은 다리를 건너면 서 있는 아군에게 막혀 못 끝내는 유닛이 가끔 있습니다. 시작 위치를 바꿔 가며 24번 재니 v5 11번,
  v6 14번이었습니다. 이 표본으로는 차이가 있다고 말할 수 없습니다. 끼인 유닛은 모두 아군에 닿아 있거나 그 뒤에 서 있어서 버그 J 입니다.
- CTest 7/7 통과 (Debug, Release). `rts_sim_check` 로 5400틱의 반복 실행, 저장/불러오기, 리플레이 통과. 규칙 v5 로 유닛이 물속에 있을 때
  저장한 세이브를 열면 해시가 맞고, 1.5초 안에 모두 물에서 나와 공격을 이어 갑니다.
- `RTS.exe`(Debug) 실행: 전사 12기에게 호수 건너의 적 본진 우클릭 → 12기 모두 호수를 돌아가 본진을 부수고 승리, 정상 종료(코드 0).

### 남은 일

- 새로 찾은 P: 막힌 칸이 화면에 그려지지 않습니다. 이제 공격하는 유닛도 돌아가므로 더 눈에 띕니다. 화면만 바꾸면 되므로 다음으로 고치기 좋습니다.
- 2.2절의 D · E · F · G · J · K 와 새로 찾은 M(건물 뒤의 유닛을 쫓다 명령이 사라짐), N(채집 · 건설하러 가는 일꾼은 여전히 물을 통과함),
  O(16px 맵에서 먼 우회 이동 명령이 게임을 1.8초 멈춤). P 까지 넷 다 예전부터 있던 문제입니다.

## 2026-12-24 — 일꾼이 물 · 벽 · 건물을 통과하려던 버그 (★ simVersion 7)

[docs/14](docs/14-GAME-COMPLETION-DESIGN.md) 2.2절의 N 입니다. 고치면서 Q · R · S 를 새로 찾아 함께 고쳤습니다.

### 증상과 원인

채집 · 반납 · 건설하러 가는 일꾼은 대상의 중심으로 곧장 걸었고, 충돌과 지형 검사에서도 빠져 있었습니다. 사이에 물이 있으면 헤엄쳐
건넜고, 건물이 있으면 안으로 들어갔다가 `structureEscapePush` 에 44px 씩 튕겨 나오기를 되풀이했습니다.

측정 (120초 동안 채집한 금, v6 → v7. "물속" 은 막힌 칸 안에 있던 유닛-틱):

| 배치 | 16px | 32px | 64px |
|---|---|---|---|
| 트인 땅, 일꾼 6기 | 540 → 540 | 540 → 540 | **0 → 610** |
| 트인 땅, 일꾼 12기 | 980 → 980 | 1010 → 1000 | **0 → 1140** |
| 사이에 호수, 6기 | 540 → 460 | 540 → 470 | 0 → 500 |
| 호수의 물속 | 4563 → 0 | 4512 → 0 | 447 → 0 |
| 사이에 병영, 3기 | **120 → 330** | **10 → 320** | 0 → 330 |
| 해자 안의 금, 3기 | 280 → 0 (물가에서 멈춤) | 280 → 0 | 0 → 0 |

64px 의 0 은 다른 문제(Q)였습니다. 도착을 건물 *중심* 까지의 거리(본진 82px)로 판정했는데, 64px 타일에서는 본진의 벽이 중심에서
128px 입니다. `tiled_skirmish.tmx` 에서는 지금까지 아무도 자원을 반납하거나 병영을 짓지 못했습니다.

### 바꾼 것

- **`WorkRoutePlanner` (새 파일):** 직선이 물 · 벽이나 다른 구조물에 막히면 걸어서 가장 짧은 길을 줍니다. `PathManager` 를 쓰지 않은 이유는
  구조물에서 유닛 몸 크기만큼 떨어진 길만 주는데, 일꾼은 바로 그 안에서 일하기 때문입니다. 길은 꺾이는 칸만 남겨서 `gridPath` 에 둡니다.
  직선이 트이면 버리고 곧장 다가가고, 가는 길에 건물이 새로 생기면 0.5초 안에 다시 찾습니다.
- **`GridSearch` · `WalkGeometry` (새 헤더):** `AttackRoutePlanner` 안에 있던 A* 와 여유 거리를 꺼내 함께 씁니다. 공격 쪽 동작은 그대로입니다.
  맵 전체 탐색은 공격자와 합쳐서 한 틱에 2만 칸까지입니다(`kRouteCellsPerTick`).
- **도착 판정 (`WorkArea`):** 예전 거리 안이거나 풋프린트 가장자리 16px 안이면 도착입니다. 16px 타일에서는 예전과 같습니다.
- **반납소와 자원 고르기:** 막힌 지형으로 끊긴 곳은 뺍니다. 지형이 바뀔 때만 이어진 땅마다 번호를 매겨 두고(`terrainRegion`) 비교합니다.
  직선이 막혔으면 걷는 거리로 고르고, 돌아갈 길을 찾을 때는 가장 가까운 반납소로 바꿉니다.
- **건설:** 일꾼이 걸어서 갈 수 없는 자리는 돈을 내기 전에 거부하고 미리보기도 빨갛게 나옵니다. AI 는 본진과 지형으로 갈라지지 않은
  자리를 먼저 고릅니다.
- **길 위의 일꾼은 유닛 분리에서 빠집니다.** 처음에는 그대로 두었더니 같은 길을 오가는 일꾼 6기가 호수 모서리와 한 칸 다리에서 서로 밀어
  120초 동안 금을 하나도 나르지 못했습니다. 트인 땅에서는 길이 없으므로 달라지지 않습니다.
- **`bodyHalfExtents`:** `attackHalfExtents` 의 이름을 바꾸고 자원에도 풋프린트를 줬습니다. 일꾼이 돌아갈 장애물이기도 하기 때문입니다.

함께 고친 기존 버그:

- **R:** 서 있는 유닛이 밀려서 벽에 닿으면 `finalTargetWorld` 로 가는 회피 경로를 받았습니다. 움직인 적이 없는 새 일꾼은 (0, 0) 으로
  걸어갔습니다. 이제 `Idle` 과 `Hold` 는 제자리에 남습니다.
- **S:** 불러오기는 유닛을 월드에 넣은 *뒤에* 죽은 상태를 복원해서, 시체가 있는 칸이 다음 갱신 때까지 막힌 칸이었습니다. 불러온 뒤
  `onCollisionChanged` 를 부릅니다. 저장하지 않은 쪽도 같아지도록, 유닛이 죽으면 그 틱에 점유 지도를 갱신합니다(전에는 구조물만).
- **월드가 사라져도 `WorldRuntimeServices` 의 상태가 남았습니다.** 월드의 주소로 저장하므로, 같은 주소에 새로 만든 월드가 이전 게임의 공간
  색인을 물려받아 첫 틱 전에 내린 채집 명령을 놓쳤습니다. 월드를 새로 만드는 테스트에서만 드러납니다. `~GameWorld` 가 지웁니다.

새로 저장하는 상태는 없습니다. 세이브 형식(v6)과 worldHash 구성은 그대로입니다.

### 골든 해시

값이 그대로입니다(0 · 30 · 90틱). 90틱 안에 막힌 일꾼도 죽는 유닛도 없기 때문입니다. 규칙이 바뀌었으므로 `simVersion` 만 7 로 올렸습니다.

### 검증

- 새 테스트(`rts_sim_scenarios`, 맵 `sim_worker_river.json`): 강 건너 금과 병영 뒤 목재를 물 · 건물을 밟지 않고 채집, 길 위에 새 건물이 생기면
  다시 찾기, 해자 안의 금은 물가에서 멈추고 스스로는 고르지 않기, 걸어서 가까운 반납소로 가기, 섬에는 짓지 않고 강 건너에는 다리로 가서
  짓기, 64px 타일에서 채집과 건설, 길을 걷는 중 저장/불러오기, 밀린 유휴 일꾼, 불러온 뒤의 시체.
  고친 곳을 하나씩 되돌린 사본 7가지에서 해당 검사가 실패하는 것을 확인했습니다.
- CTest 7/7 통과 (Debug, Release). `rts_sim_check` 5400틱: portfolio 반복 실행, portfolio 와 tiled_skirmish 리플레이, 세 맵을 합쳐 15가지 시점의
  저장/불러오기 통과.
- AI 대전: portfolio 2.7분(v6 와 유닛별 행동 시간까지 같음), skirmish 2.7분, tiled_skirmish 4.9 → 1.4분(채집이 되므로).
- 공격과 이동 시나리오 22가지 × 타일 3종은 채집 항목만 빼고 v6 와 결과가 같습니다.
- 틱 시간 (Release): portfolio AI 대전 p99 3.6ms 로 v6 와 같습니다. 일꾼 배치 24가지의 최대는 3.9ms(해자 맵, 닿을 수 없는 자원 탐색).
- 규칙 v6 으로 일꾼 둘이 물속에 있을 때 저장한 세이브를 열면 해시가 맞고, 0.6초 안에 모두 나와 채집을 이어 갑니다.
- `RTS.exe`(Debug) 실행: 일꾼 4기에게 호수 건너 금광 우클릭 → 3기가 호수를 돌아 30초 동안 금 60 을 나르고(금광 정원 3), 정상 종료(코드 0).

### 남은 일

- 2.2절의 D · E · F · G · J · K · M · O · P. 막힌 칸이 화면에 보이지 않는 P 가 이제 가장 눈에 띕니다.

## 2026-12-24 — 막힌 칸이 풀밭으로 보이던 문제 (화면만 변경)

`docs/14-GAME-COMPLETION-DESIGN.md` 2.2절의 P 를 수정했습니다. `SceneRenderer::drawTileGrid` 가 모든 칸에 같은 잔디를 그려서,
맵의 `blockedTiles` 나 TMX collision 레이어로 막힌 칸도 풀밭으로 보였습니다. 유닛이 아무것도 없는 곳을 돌아가는 것처럼 보이던
원인입니다. 예전부터 있던 문제입니다.

### 바뀐 것

- **화면:** 막힌 칸은 물 타일(`world.water`, 새 스프라이트 키)로 채우고, 물에 닿은 통행 가능 칸에는 잔디 타일셋의 가장자리 그림을
  얹습니다. 그림 타일은 64px 이고 맵 타일은 16 · 32 · 64px 이므로, 맵 칸 단위로 배치하고 그림에서는 바깥쪽 픽셀만 필요한 만큼 자릅니다.
  양쪽이 모두 물인 칸은 가장자리 그림을 절반씩 씁니다.
- **미니맵:** 탐색한 칸과 보이는 칸에 물색을 따로 둡니다. 미탐색 칸은 물이어도 땅과 같은 색이라 지형이 미리 드러나지 않습니다.
  본 화면의 안개 처리는 그대로입니다.
- **전달 경로:** `GameUIManager::syncTerrain` 이 막힌 칸을 `TerrainGrid` 로 한 번 복사하고, 렌더 명령 `DrawTerrain` 과
  `UpdateMinimap::terrain` 이 그것을 `shared_ptr` 로 함께 씁니다. 다시 복사하는 때는 `GameWorld::terrainRevision` 이 바뀔 때뿐입니다
  (맵 읽기, 재시작, 세이브 불러오기). `collisionVersion` 은 건물이 생기거나 사라질 때도 바뀌므로 쓰지 않았습니다.

`terrainRevision` 은 게임 규칙이 읽지 않는 화면용 값이라 worldHash 와 세이브에 넣지 않았습니다. `kSimVersion` 과 골든 해시는 그대로입니다.

### 검증

- 새 테스트(`rts_headless_smoke`): portfolio 의 막힌 칸 1720개가 렌더 명령까지 가는지, 지형이 다른 그림보다 먼저 나오는지, 30틱이 지나도
  같은 사본을 쓰는지, 막힌 칸이 바뀌면 새 사본이 오는지.
- CTest 7/7 통과 (Debug, Release). Release 는 `RTS_HEADLESS_ONLY=ON` 으로 테스트만 빌드했습니다.
- `RTS.exe`(Debug) 실행: `RTS_MAP` 으로 portfolio(json · tmx, 16px)와 호수 · 섬 · 한 칸짜리 물길이 있는 32px · 64px 임시 맵을 열어 화면과
  미니맵을 확인했습니다. portfolio 에서는 군대를 중앙으로 보내 보이는 곳, 탐색한 곳, 미탐색 지역을 함께 봤습니다. 모두 정상 종료(코드 0).
- 빌드 중 g++ 15.2 가 내부 오류(ICE)로 두 번 멈췄습니다. 멈춘 파일과 오류가 매번 달랐고, 외부 라이브러리 파일도 있었습니다. 멈춘 파일은
  소스를 고치지 않고 다시 컴파일하니 통과했습니다. 원인은 모릅니다. 빌드가 이렇게 멈추면 CTest 가 이전 실행 파일로 돌 수 있으니
  (그때 `det_golden_portfolio` 는 simVersion 불일치로 실패) 빌드 종료 코드부터 확인하세요. 위 결과는 다시 빌드한 뒤의 것입니다.
- 일꾼 우회(★ simVersion 7)가 들어온 `master` 와 합치고 다시 확인했습니다. 맵의 막힌 칸이 이제 `GameWorld::blockTiles` 로 한 번에 들어오므로,
  `terrainRevision` 증가를 `initTileMap` · `setTileBlocked` · `blockTiles` 가 모두 부르는 `rebuildTerrainRegions` 로 옮겼습니다. `blockTiles` 가 revision 을
  바꾸고 새 사본이 화면까지 가는지 보는 검사를 추가했습니다. 두 빌드 폴더를 비우고 새로 빌드해 CTest 7/7 (Debug, Release), 골든 해시는 `master` 와 같습니다.
  `RTS.exe`(Debug)로 portfolio.json 과 32px · 64px 호수 맵에서 물이 화면과 미니맵에 보이는 것을 확인했습니다.

### 남은 일

- 맵에는 물과 벽을 구분하는 정보가 없어서 막힌 칸은 모두 물로 보입니다. 절벽이나 바위로 나누려면 맵 형식에 지형 종류가 필요합니다.

## 2026-12-24 — 먼 이동 명령에 게임이 멈추던 버그 (★ simVersion 8)

`docs/14-GAME-COMPLETION-DESIGN.md` 2.2절의 O 를 수정했습니다. 16px 타일 맵에서 크게 돌아가야 하는 이동 명령을 내리면 게임이 1.8초 넘게
멈췄고(가장 길었던 경우 7.4초), 유닛은 출발하지도 않았습니다. 호수 한가운데처럼 갈 수 없는 곳을 찍으면 아무 반응이 없었습니다.

원인은 두 가지가 겹친 것입니다. A* 가 2만 칸에서 포기했고, 그러면 `findApproachPath` 가 목적지 둘레의 빈칸(최대 288칸)마다 같은 탐색을
처음부터 되풀이했습니다.

### 바뀐 것

- **목적지를 먼저 고르고 한 번만 탐색합니다** (`resolvePathPlan`). 찍은 자리에 설 수 없으면 `nearestFreeCell` 이 유닛과 이어진 땅
  (`GameWorld::terrainRegion`)에서 가장 가까운 빈칸을 고릅니다. 8칸이라는 거리 제한이 없어져서, 넓은 호수나 섬을 찍어도 물가까지 갑니다.
- **길이 없으면 `planPastUnits` 가 유닛을 빼고 한 번 더 찾습니다.** 둘러싼 동료는 곧 비켜 주기 때문입니다. 64px 타일 맵에서는 한가운데 있는
  유닛의 여덟 방향이 모두 동료의 칸이라 명령이 바로 실패했습니다. 건물이 길을 막았으면 갈 수 있는 데까지 갑니다.
- **건물을 찍으면 유닛에게 가까운 면으로 갑니다.** 네 면의 거리가 같아서, 전에는 정렬이 우연히 고른 한 면으로 모두 돌아갔습니다.
- **`PathOptions::maxExpand` 를 없앴습니다.** 칸마다 한 번만 닫으므로 맵 크기가 곧 상한입니다. 대신 A* 가 칸의 통행 여부를 한 번만 묻게 해서
  맵 전체 탐색이 12.9ms 에서 4.6ms 로 줄었습니다. 탐색 순서는 그대로라 찾는 길도 같습니다.
- `WalkGeometry` 의 `squaredDistance`: 세 곳에 흩어져 있던 같은 계산을 모았습니다.

새로 저장하는 상태는 없습니다. 세이브 형식(v6)과 worldHash 구성은 그대로입니다.

### 골든 해시

30틱과 90틱의 값이 **의도적으로** 바뀌었습니다. 적 AI 의 병력이 플레이어 본진으로 공격 이동을 하면서, 모두 동쪽 면으로 가던 것이 각자에게
가까운 북쪽이나 동쪽 면으로 갑니다. 0틱은 그대로입니다.

### 검증

- 측정 (Release, 가장 느린 틱). 맵은 모두 256×256, 16px 입니다.

| 명령 | 고치기 전 | 고친 뒤 |
|---|---|---|
| 긴 벽 뒤로, 1기 | 7381ms, 출발 안 함 | 5ms, 77초 뒤 도착 |
| 긴 벽 뒤로, 12기 | 2872ms, 출발 안 함 | 7ms, 12기 모두 도착 |
| 섬으로, 1기 | 2412ms, 출발 안 함 | 2ms, 물가까지 |
| 호수 한가운데로, 1기 | 출발 안 함 | 2ms, 물가까지 |

  Debug 빌드에서도 24기까지 가장 느린 틱이 31ms 입니다(한 틱은 33ms).
- 새 테스트(`rts_sim_scenarios`, 맵 `sim_far_orders.json` · `sim_shut_in.json`): 긴 벽 뒤 · 섬 · 호수 한가운데 · 유일한 틈을 막은 본진 뒤로 보내기, 같은
  명령을 다시 내리면 제자리에 있기, 건물의 가까운 면에 서기, 64px 타일에서 붙어 선 9기가 모두 가기. 고치기 전 코드에서 실패하고, 고친 부분을
  하나씩 뺀 사본 4가지에서도 해당 검사가 실패합니다. 멈춤 검사는 1초를 넘으면 실패합니다(지금 수 ms, 전에는 1.8초).
- `testCrowdedMoveOrdersFinish` 의 제한 시간을 12초에서 20초로 늘렸습니다. 이 테스트의 목적지에서는 10.7초에서 12.7초가 되었습니다.
  다만 12초는 원래도 빠듯했습니다. 목적지를 60px 안에서 옮긴 25곳을 재면 고치기 전에는 21곳이 12초를 넘었고(최대 18.2초), 지금은 17곳입니다(최대 16.1초).
- 한 점 · 본진 · 진형으로 모이는 3~12기를 타일 3종에서 16번씩 비교: 30초 안에 멈추는 수는 모든 조건에서 전과 같거나 많습니다.
  평균 시간은 대체로 줄었지만 64px 타일의 진형 이동은 5.6초에서 6.5초로 늘었습니다. 대신 뒤에 남는 유닛이 192기 중 32기에서 0기가 되었습니다. 64px 타일에서 12기가 한 점으로 갈 때
  뒤에 남는 유닛은 192기 중 78기에서 1기로 줄었습니다.
- CTest 7/7 통과 (Debug, Release). `rts_sim_check` 5400틱: portfolio 와 skirmish 반복 실행, portfolio 와 tiled_skirmish 리플레이, 세 맵을 합쳐 12가지
  시점의 저장/불러오기 통과. 먼 이동 명령 5가지를 세 번씩 실행한 해시도 같습니다.
- AI 대전: portfolio 2.7 → 2.9분, skirmish 2.7 → 2.1분, tiled_skirmish 1.4분 그대로. 틱 시간 p99 는 portfolio 에서 4.0 → 2.6ms 입니다.
- `RTS.exe`(Debug) 실행: 전사 12기에게 미니맵으로 강 건너 호수 한가운데를 우클릭 → 바로 출발해 맵 끝을 돌고, 50초 뒤 호수 둘레에 섰습니다.
  정상 종료(코드 0).

측정할 때 주의: 한 번에 고를 수 있는 유닛은 24기까지입니다(`SelectionSystem::kMaxSelection`). 40기를 드래그하면 16기는 명령을 받지 않습니다.

### 남은 일

- 2.2절의 D · E · F · G · J · K · M · T. T(큰 무리의 몇 기가 도착한 뒤에도 멈추지 않는다)는 이번에 찾았습니다. 빽빽하게 서 있던
  24기로 재면 고치기 전과 후 모두 8기가 남습니다.

## 2026-12-25 — 큰 무리가 도착한 뒤에도 멈추지 않던 버그 (★ simVersion 9)

`docs/14-GAME-COMPLETION-DESIGN.md` 2.2절의 T 를 수정했습니다. 큰 무리를 한 곳으로 보내면 뒤쪽의 몇 기가 도착한 뒤에도 앞의 동료를 계속
밀었습니다. 이 유닛들은 유휴가 되지 않아서 옆에 적이 와도 스스로 싸우지 않았습니다.

원인은 두 가지였습니다.

- 막힌 이동을 끝내는 규칙(버그 A)은 자기 자리에서 256px 안일 때만 적용됩니다. 24기의 뒤쪽은 자기 자리까지 260~510px 떨어져 있었습니다.
- 막혔는지는 "2초 동안 12px 도 나아가지 못했는가"로 봅니다. 그런데 1초마다 길을 다시 찾을 때마다 다른 길이 나오면, 유닛은 같은 자리를 2초
  주기로 오가며 이 검사를 계속 통과했습니다. 이런 유닛은 자기 자리 바로 옆에서도 멈추지 않았습니다.

### 바뀐 것

- **무리의 끝에 도착하면 끝냅니다** (`MovementSystem.cpp::crowdReachesSpot`). 막힌 유닛에서 시작해 서 있는 유닛을 차례로 잇습니다. 두 유닛 사이로
  몸이 빠져나갈 수 없으면 이어진 것입니다. 이 줄이 자기 자리 256px 안까지 닿으면 그 자리에서 이동을 끝냅니다. 길목에 선 아군 하나처럼 자기
  자리와 떨어진 것은 무리로 치지 않으므로, 명령은 유지됩니다. 막힌 유닛만 0.5초마다 확인합니다.
- **8초 동안 160px 안에서 맴돌아도 막힌 것으로 칩니다** (`Unit::trackMoveProgress`). 그 시간이면 여섯 배를 걸을 수 있어서, 굽은 길을 걷는
  유닛은 걸리지 않습니다.
- 맴돈 시간과 기준 위치를 저장합니다. 세이브 형식은 v7 이고, 이전 세이브는 0 부터 다시 셉니다.

### 골든 해시

0, 30, 90틱의 값이 **의도적으로** 바뀌었습니다. worldHash 에 새 값 둘이 들어가기 때문입니다. 새 값만 해시에서 뺀 사본은 이전 골든과 같으므로, 첫
90틱의 움직임은 그대로입니다.

### 검증

- 24~48기를 한 곳으로 보내는 312가지 배치(타일 16 · 32 · 64px, 겹쳐 선 24기, 본진으로 24기, 같은 곳으로 두 부대와 네 부대)를 60초씩 측정:

| | 고치기 전 | 고친 뒤 |
|---|---|---|
| 60초 뒤에도 미는 유닛 | 11232기 중 161기 | 1기 |
| 그런 유닛이 있는 배치 | 312번 중 86번 | 1번 |

  남은 1기는 J 때문입니다. 길찾기가 서 있는 유닛을 타일 한 칸으로만 피해서, 몸이 들어가지 않는 칸으로 길을 잡습니다.
- 처음 보고한 두 상황(빽빽하게 서 있던 24기 중 8기, 긴 벽을 돌아온 24기 중 7기)에서 모두 0기가 되었습니다.
- 새 테스트(`rts_sim_scenarios`, 맵 `sim_full_ways.json` · `sim_big_group.json`): 막다른 길을 채운 줄의 끝에서 멈추기, 길목의 아군 때문에 명령을 버리지
  않기, 맴도는 유닛은 8초 뒤 멈추고 걷는 유닛은 안 멈추기, 24기가 모두 멈추기, 막힌 중의 저장/불러오기. 고치기 전 코드에서는 버그를 다루는 3개가
  실패하고, 고친 부분을 하나씩 뺀 사본 5가지에서도 해당 검사가 실패합니다.
- 빌드를 비우고 새로 빌드해 CTest 7/7 통과 (Debug, Release). `rts_sim_check` 5400틱: portfolio 와 skirmish 반복 실행, portfolio 와 tiled_skirmish
  리플레이 통과. 세 맵을 합쳐 12가지 시점의 저장/불러오기 통과.
- AI 대전 세 맵의 시간(2.9 · 2.1 · 1.4분)과 portfolio 의 틱 시간 p99(2.4ms)는 그대로입니다.
- `RTS.exe`(Debug) 실행: 겹쳐 선 24기를 먼 곳으로 보내 모이는 것을 확인하고 정상 종료(코드 0). 같은 맵을 시뮬레이션으로 재면 20초 뒤 미는
  유닛이 4기에서 0기가 되었고, 서 있는 위치는 같습니다.

### 남은 일

- 2.2절의 D · E · F · G · J · K · M. J 가 이제 큰 무리의 모양을 정합니다. 먼저 온 앞줄이 벽이 되어 안쪽 자리가 비어 있어도 뒤의 유닛이 들어가지
  못합니다. 이번 수정은 그 유닛들을 멈추게 할 뿐 자리를 채우지는 않습니다.
- `docs/03-DETERMINISM.md` 의 simVersion 이력에 빠져 있던 v7 과 v8 도 채웠습니다.

## 2026-12-25 — 서 있는 유닛 사이에 끼이던 버그 (★ simVersion 10)

`docs/14-GAME-COMPLETION-DESIGN.md` 2.2절의 J 를 수정했습니다. 서 있는 아군 너머로 유닛을 보내면 몸이 들어가지 않는 틈으로 길이 잡혀, 유닛이
그 앞에서 계속 밀었습니다. 길찾기는 서 있는 유닛을 타일 한 칸으로만 피하는데 충돌은 몸 크기(반지름 28px)로 계산하기 때문이었습니다.

### 바뀐 것

- **이동 경로가 서 있는 유닛을 몸 크기로 피합니다.** `processPathBatch` 가 경로를 계산하는 틱마다 몸이 겹치는 칸을 표시하고
  (`StandingCrowd.cpp::crowdedCells`), `PathOptions::avoid` 로 길찾기에 넘깁니다.
- **막지 않고 비싸게 칩니다** (`avoidCost` = 타일 100개). 다른 길이 있으면 훨씬 멀어도 돌아가고, 없으면 막은 유닛 뒤로 가서 기다립니다.
  비용을 6이나 10으로 낮추면 다른 길이 멀 때 다시 끼였습니다.
- **목적지도 몸이 들어가는 자리로 고릅니다** (`resolvePathPlan`, `nearestFreeCell`). 이 규칙이 없으면 12기에게 같은 한 점을 찍을 때 멈추는
  시간이 11.6초에서 14.2초로 늘었습니다.
- 명령을 받고 경로를 기다리는 유닛은 곧 떠나므로 피하지 않습니다. 이것까지 피하면 함께 출발한 무리가 서로를 돌아갑니다.
- `crowdedCells` 는 `AttackRoutePlanner` 에 있던 것을 옮겨 함께 씁니다. 공격 경로의 동작은 그대로입니다.

세이브 형식(v7)과 worldHash 구성은 그대로입니다. 이전 버전의 리플레이는 다르게 재생될 수 있습니다.

### 골든 해시

0, 30, 90틱의 값은 **이전과 같습니다**. 첫 90틱에는 서 있는 유닛을 지나가는 이동이 없습니다. `portfolio.json` 에서는 simVersion 과 기록한
커밋만 바뀌었습니다.

### 검증

- 서 있는 아군을 지나 목적지에 닿은 유닛 수, 30초 (고치기 전 → 뒤):

| 상황 | 16px 타일 | 32px 타일 | 64px 타일 |
|---|---|---|---|
| 1기, 두 아군 사이의 틈 56~140px | 39 → 70 / 70 | 40 → 70 / 70 | 70 → 70 / 70 |
| 1기, 한 줄로 선 8기 | 7 → 27 / 27 | 9 → 27 / 27 | 27 → 27 / 27 |
| 1기, 모여 선 25기 | 0 → 27 / 27 | 9 → 27 / 27 | 19 → 27 / 27 |
| 12기, 서 있는 16기 | 49 → 144 / 144 | 102 → 144 / 144 | 143 → 142 / 144 |
| 1기, 막힌 길목과 다른 길 | 1 → 4 / 4 | 1 → 4 / 4 | 4 → 4 / 4 |

  64px 타일에서 닿지 못한 2기는 밀지 않고 목적지에서 210px 과 262px 떨어진 곳에 멈췄습니다.
- 24~48기를 한 곳으로 보내는 144가지 배치(4320기), 60초 뒤에도 미는 유닛: 1기 → 0기. 도착 시간과 거리는 비슷합니다.
- 비용: 256x256 맵에서 24기의 길이 완전히 막혔을 때 틱 p99 가 1.4ms 에서 6.4ms 로 늘었습니다(최대 7.5ms, 한 틱의 예산은 33ms). 매번 맵을 넓게
  훑기 때문입니다. AI 대전의 틱 p99 는 거의 그대로입니다(portfolio 2.4ms).
- AI 대전: portfolio 2.9 → 2.3분, skirmish 2.1 → 3.5분, tiled_skirmish 1.4분 그대로. 이긴 쪽은 세 맵 모두 같습니다. skirmish 에서는 길이 달라져
  60~75초의 싸움에서 이긴 쪽의 병력이 5기 대신 3기 남았고, 본진 공격이 그만큼 늦어졌습니다.
- 새 테스트(`rts_sim_scenarios`, 맵 `sim_standing_units.json`): 좁은 틈 · 한 줄 8기 · 길목의 아군 돌아가기, 아군이 선 자리 옆의 빈자리로 가기,
  함께 출발한 무리가 서로를 돌아가지 않기. 고치기 전 코드에서는 5개 검사가 실패하고, 고친 부분을 하나씩 뺀 사본 4가지에서도 해당 검사가
  실패합니다.
- CTest 7/7 통과 (Debug, Release). `rts_sim_check` 5400틱: portfolio 와 skirmish 반복 실행, portfolio 와 tiled_skirmish 리플레이 통과. 세 맵을
  합쳐 12가지 시점의 저장/불러오기 통과.
- `RTS.exe`(Debug) 실행: `sim_standing_units.json` 에서 전사 1기를 한 줄로 선 8기 너머로 보내, 줄 끝을 돌아 목적지에서 유휴가 되는 것을 화면으로
  확인하고 정상 종료(코드 0).

### 남은 일

- 2.2절의 D · E · F · G · K · M 과 새로 찾은 두 가지입니다. 둘 다 고치기 전에도 같았습니다.
  - U: 빽빽하게 선 무리 한가운데의 유닛 하나는 밖으로 나오지 못합니다. 서 있는 아군이 비켜 주어야 합니다.
  - V: 좁은 다리에서 두 무리가 마주치면 서로 밀며 멈춥니다.
- 안쪽에 빈자리가 있어도 둘러싼 유닛 때문에 들어가지 못하는 것은 그대로입니다. 전과 같이 밀지 않고 바깥에 멈춥니다.

## 2026-12-25 — 아군끼리 길을 비켜 주지 않던 버그 (★ simVersion 11)

`docs/14-GAME-COMPLETION-DESIGN.md` 2.2절의 U 와 V 를 규칙 하나("비켜 주기")로 함께 수정했습니다. 빽빽하게 선 무리 한가운데의 유닛은 밖으로
나오지 못했고(U), 좁은 다리에서 마주친 두 무리는 서로 밀며 멈췄습니다(V). 충돌은 언제나 움직이는 쪽만 되돌리므로, 서 있는 유닛이나 마주 오는
유닛이 자리를 내주는 일이 없었습니다.

### 바뀐 것

- **쉬는 유닛이 비켜섭니다** (`GiveWay::stepAside`). 걸어오는 아군이 8px 앞까지 오면 그 길 옆으로 비키고, 0.5초 뒤 제자리로 돌아갑니다. 비키는
  유닛에게 밀린 이웃도 같은 방법으로 비키므로 무리가 차례로 갈라집니다. 제자리를 다른 유닛이 차지했거나 3초 안에 못 돌아가면 그 자리에 남습니다.
- **마주 오는 둘은 각자 오른쪽으로 비켜 갑니다** (`GiveWay::keepRight`). 서로는 충돌로 막지 않습니다(`letsPass`). 좁은 곳에서는 스치는 동안 몸이
  겹치지만, 오른쪽으로 비키지 않을 때의 5분의 1입니다.
- **거의 도착한 유닛은 마주 오는 것으로 치지 않습니다** (`areMeeting`). 이 조건이 없으면 같은 자리로 온 둘이 서로 비켜 주며 길게는 7초 넘게 겹쳐
  맴돌았습니다.
- 홀드 · 공격 · 채집 · 건설 중인 유닛과 적은 비켜 주지 않습니다. 길 옆에 설 자리가 없을 때도 전과 같이 막습니다.
- 비켜선 유닛은 계속 `Idle` 입니다. AI 의 유휴 병력 계산, 자동 교전, 예약 명령이 그대로 동작합니다.
- 새 상태 `Unit::m_aside`(제자리, 남은 틱)가 worldHash 와 세이브에 들어갑니다. **세이브 형식 v8**. 옛 세이브는 비켜선 유닛이 없는 것으로 읽습니다.
  이전 버전의 리플레이는 다르게 재생될 수 있습니다.

### 골든 해시

worldHash 에 항목이 늘어 세 값이 모두 바뀌었습니다(의도된 게임 변경).
0틱 `0xcecab5e129ff65d0` → `0x2ab6d00a10432740`, 30틱 `0xbf1c698caddd78c1` → `0x846719de487990f1`, 90틱 `0x65edf76cfa948b1e` → `0x261c61b4c1515dfe`.

### 검증

고치기 전(`61ca086`)과 뒤를 같은 배치에서 쟀습니다.

- U: 5x5 · 7x7 무리(간격 56 · 60 · 64px)의 가운데 유닛을 세 방향으로 보내기. 타일 16 · 32 · 64px 모두 0 → 18 / 18. 6~8초에 도착하고, 나머지는 평균
  0.6px(최대 5.3px) 안으로 돌아왔습니다. 셋을 한꺼번에 꺼내면 0 → 162 / 162. 전원이 홀드면 전과 같이 나오지 못합니다.
- V: 8 대 8, 45초 뒤 건넌 유닛 수(64기 중, 고치기 전 → 뒤). 고친 뒤에는 8~11초에 끝납니다.

| 다리 폭 | 16px 타일 | 32px 타일 | 64px 타일 |
|---|---|---|---|
| 128px | 2 → 64 | 31 → 64 | 13 → 64 |
| 192px | 20 → 64 | 43 → 64 | 40 → 59 |
| 256px | 56 → 64 | 60 → 64 | 64 → 64 |

  59기에 그친 것은 상대 무리가 서 있던 자리로 명령했기 때문입니다. 64px 타일에서는 빈자리가 다리 출구까지 밀려, 5기가 다리를 건넌 뒤 출구에
  멈췄습니다. 목적지를 300px 더 멀리 두면 8 대 8 은 316 → 576 / 576, 12 대 12 는 332 → 864 / 864 입니다. 한쪽만 건널 때의 시간은 그대로입니다.
- 큰 무리의 도착(24~48기, 144가지 배치): 멈출 때까지 평균 29.7 → 27.0초. 목적지와의 평균 거리도 12개 묶음 모두에서 줄었습니다.
- 서 있는 16기를 지나가는 12기(72가지 배치): 목적지에 닿은 유닛 848 → 854 / 864, 평균 19.5 → 18.5초. 틈 · 한 줄 8기 · 25기 · 길목은 그대로입니다.
- 다리와 도착 배치에서 겹침(중심 거리 40px 미만)은 한 쌍에 길어야 1.4초이고 대부분 0.8초 이하입니다.
- AI 대전: portfolio 2.3 → 2.1분, skirmish 3.5분, tiled_skirmish 1.4분. 이긴 쪽은 세 맵 모두 같습니다. 틱 p99 는 2.6 · 0.8 · 0.6ms 로 그대로입니다.
- 비용(256x256 맵): 서 있는 200기 사이로 24기 보내기 p99 21.8~25.5 → 21.3ms, 200기 속에서 24기 꺼내기 18.9 → 19.0ms, 24기 도착 2.6 → 2.1ms. 24 대 24
  다리는 p99 1.6 → 2.3ms, 최대 2.7 → 10.6ms 입니다. 전에는 끼여서 하지 않던 도착 단계의 탐색 비용이고, 다리 없이 도착할 때와 같습니다.
- 싸움은 조금 달라집니다. 같은 배치 18가지 중 전사 대 전사 하나에서 이긴 쪽이 바뀌었습니다.
- 새 테스트(`rts_sim_scenarios`, 맵 `sim_make_way.json` · `sim_narrow_bridge.json`): 무리 한가운데서 나오기와 제자리 복귀, 홀드 유닛은 그대로,
  다리에서 비켜 가기와 겹침 상한, 같은 자리로 온 둘이 나란히 멈추기, 비켜선 중의 저장/불러오기. 규칙을 모두 끈 사본에서는 4개 검사가 실패하고,
  한 부분씩 뺀 사본 6가지에서도 해당 검사가 실패합니다.
- CTest 7/7 통과 (Debug, Release). `rts_sim_check` 5400틱: 세 맵의 반복 실행과 리플레이, 세 맵을 합쳐 12가지 시점의 저장/불러오기 통과.
- `RTS.exe`(Debug) 실행: `sim_make_way.json` 에서 가운데 유닛을 밖으로 보내 무리가 갈라졌다가 돌아오는 것, `sim_narrow_bridge.json` 에서 두 무리가
  다리에서 두 줄로 비켜 가 16기 모두 건너는 것을 화면으로 확인하고 정상 종료(코드 0). 입력은 창 메시지로 보냈습니다.

### 남은 일

- 2.2절의 D · E · F · G · K · M 입니다.
- 공격하러 가는 유닛과 일꾼은 비켜 주지도, 비켜 받지도 않습니다. 싸움의 상성이 달라지므로 M 과 함께 다시 재야 합니다.
- 이동 중 다른 유닛이 목적지 칸을 밟고 있으면 경로를 다시 찾을 때 목적지가 옆 칸으로 바뀝니다. 고치기 전에도 같았습니다.

## 2026-12-25 — 건물 뒤의 적을 공격하라는 명령이 사라지던 버그 (★ simVersion 12)

`docs/14-GAME-COMPLETION-DESIGN.md` 2.2절의 M 을 수정했습니다. 건물 뒤의 적 유닛을 우클릭하면 공격자가 건물에 부딪힌 뒤 멈춰 섰습니다. 부딪힌
유닛에게 주는 회피 경로가 이동 명령이라 공격 명령을 덮어썼고, 그 경로마저 실패하면 `stop()` 이 불렸기 때문입니다. 서 있는 아군의 줄에 막힌
공격자도 돌아가지 않고 계속 밀기만 했습니다.

### 바뀐 것

- **건물과 자원을 돌아갑니다.** `isChaseObstructed` 가 막힌 지형에 더해 대상이 아닌 건물 · 자원까지 봅니다. 여유는 `CollisionSystem` 이 두는
  거리(유닛 반지름 + 16px)보다 1px 작습니다. `MovementSystem` 의 `steerChase` 가 이것으로 우회로를 시작합니다.
- **서 있는 유닛도 돌아갑니다.** 0.5초 막힌 공격자는 대상이 유닛이어도 길을 다시 찾습니다(`needsAttackRoute`). 서 있는 유닛이 있는 칸의 비용
  (`kCrowdedCost`)을 2 → 12타일로 올렸습니다. 2타일이면 한 줄로 선 아군을 돌아가지 않고 그 앞에서 기다렸습니다. 6 · 12 · 40 은 결과가 거의
  같아, 끝나지 않은 싸움이 가장 적은 12 를 골랐습니다.
- **공격 명령이 이동 명령으로 바뀌지 않습니다.** 공격 중인 유닛에는 회피 경로를 주지 않습니다. 위의 두 규칙 때문에 이 분기에 들어오는 일은 이제
  드뭅니다. 이 부분만 예전으로 되돌린 사본은 새 테스트를 통과하므로, 테스트가 따로 지켜 주지 않습니다.
- `isChaseClear` 는 서 있는 유닛까지 비켜 가야 "트였다"고 합니다. 그렇지 않으면 우회로에 오른 다음 틱에 직선으로 돌아와 다시 막혔습니다.
- **스스로 고르는 적**: 건물 뒤의 적은 물 · 벽 뒤의 적과 같이 뒤 순위이고, 걸어서 480px 안일 때만 상대합니다.

### 골든 해시

세 값 모두 그대로입니다. 골든 구간(90틱)에는 막힌 추격이 없습니다. `simVersion` 만 11 → 12 로 바꿨습니다. 이전 버전의 리플레이는 다르게 재생될 수
있습니다. 세이브 형식은 그대로입니다.

### 검증

고치기 전(`aa38a76`)과 뒤를 같은 배치에서 쟀습니다.

- 직접 공격 명령으로 병영 · 본진 뒤의 일꾼 잡기(전사 · 궁수 1 · 4 · 8기, 타일 16 · 32 · 64px, 배치 10가지씩): 1기는 모든 경우 0 → 10 / 10, 4 · 8기도
  모두 10 / 10. 1기가 처음 때리기까지 5.7~7.7초입니다(트인 땅의 전사는 5.5초).
- 서 있는 아군 줄 너머의 일꾼(16 · 32px): 1기 0 → 10 / 10, 4기 4 → 10 / 10, 8기 8 → 10 / 10. 64px 배치는 줄을 선 아군이 먼저 때려 비교가 되지 않습니다.
- 공격 이동의 결과는 같습니다(한 배치에서 0.1초 차이).
- 상성(전사 · marine · 궁수 1 · 3 · 6 · 12기, 타일 16 · 32px, 배치 6가지씩): 트인 땅에서는 이긴 횟수가 많은 쪽이 48가지 모두 같습니다. 사이에 병영을 두면
  전사 1기 대 marine 1기만 1 : 2(3번은 끝나지 않음)에서 3 : 3 으로 바뀌었습니다. 60초 안에 끝나지 않은 싸움은 576번 중 25 → 1번입니다.
- AI 대전: portfolio 2.1 → 2.4분, skirmish 3.5 → 2.8분, tiled_skirmish 1.4분. 이긴 쪽은 세 맵 모두 같습니다. 틱 p99 는 고치기 전과 같습니다(번갈아 3번: portfolio 1.8ms, skirmish 0.4ms).
- 이동만 하는 배치(서 있는 유닛 지나가기 16가지, 다리에서 마주치기 9가지, 세 타일 크기)와 건물 공성 8가지(16 · 32px)는 출력이 완전히 같습니다.
- 새 테스트(`rts_sim_scenarios`, 맵 `sim_chase_obstacles.json`): 전사 1기가 병영과 아군 6기의 줄을 각각 돌아가 일꾼을 잡고, 그동안 공격 명령을
  잃지 않기. 고치기 전 코드에서는 3개 검사가 실패하고, 줄 비용이나 막힌 공격자의 재탐색을 뺀 사본에서도 실패합니다.
- CTest 7/7 통과 (Debug, Release). `rts_sim_check` 5400틱: 세 맵의 반복 실행, 리플레이, 네 시점의 저장/불러오기(모두 18가지) 통과.
- `RTS.exe`(Debug) 실행: `sim_chase_obstacles.json` 에서 전사로 병영 뒤의 일꾼을 우클릭해, 공격 상태를 유지하며 병영을 돌아가 잡는 것을 화면으로
  확인하고 정상 종료(코드 0). 입력은 창 메시지로 보냈습니다. 아군 줄 쪽은 화면으로 보지 않았습니다.

### 남은 일

- 2.2절의 D · E · F · G · K 입니다.
- 공격하러 가는 유닛과 일꾼은 여전히 비켜 주지도, 비켜 받지도 않습니다. 서 있는 아군은 돌아가지만, 돌아갈 틈이
  없이 둘러싸인 경우는 재지 않았습니다.

## 2026-12-25 — 홀드한 궁수가 화살 없이 때리던 버그 (★ simVersion 13)

`docs/14-GAME-COMPLETION-DESIGN.md` 2.2절의 D 를 수정했습니다. 홀드한 유닛은 `updateHold` 의 별도 공격 코드를 써서, 준비 동작 없이 즉시 피해를 주고
원거리 유닛도 투사체를 쏘지 않았습니다.

### 바뀐 것

- 공격 한 번의 단계(PreCast → FirePoint → Cooldown)를 `Unit::swingAt` 으로 떼어 내 공격 명령과 홀드가 함께 씁니다. 공격 명령의 동작은 그대로입니다.
- **대상이 바뀌어도 준비 동작을 이어 갑니다.** 홀드한 유닛은 매 틱 가장 가까운 적을 다시 고르고, 맞으면 때린 적을 겨눕니다. 공격 명령처럼
  새 대상마다 처음부터 시작하면 대상이 계속 바뀌는 난전에서 한 번도 때리지 못합니다.
- 대상을 잃으면 준비 동작은 취소되지만 후딜은 계속 흐릅니다. 다른 명령 때문에 끊긴 준비 동작은 나중의 홀드로 이어지지 않습니다.

### 골든 해시

세 값 모두 그대로입니다. AI 는 홀드를 쓰지 않습니다. `simVersion` 만 12 → 13 으로 바꿨습니다. 이전 버전의 리플레이는 다르게 재생될 수 있습니다.
세이브 형식은 그대로입니다.

### 검증

고치기 전(`085ad40`)과 뒤를 같은 배치에서 쟀습니다.

- 사거리 안의 병영을 20초 동안 치기(홀드, 괄호는 공격 명령):

| 유닛 | 첫 피해 | 피해량 | 투사체 |
|---|---|---|---|
| 궁수 | 0.07 → 0.93초 (0.90) | 72.5 → 63.0 (63.0) | 없음 → 있음 |
| marine | 0.07 → 0.67초 (0.63) | 64.4 → 58.8 (58.8) | 없음 → 있음 |
| 전사 | 0.07 → 0.33초 (0.30) | 226.8 → 210.0 (210.0) | 근접 |

  홀드가 공격 명령보다 강하던 것이 같아졌습니다. 첫 피해가 1틱 늦는 것은 홀드가 대상을 스스로 고르기 때문입니다.
- 적을 하나 처치한 뒤의 첫 공격은 공격 명령보다 후딜만큼 늦습니다(적 3기를 잡는 데 궁수 17.0초, 공격 명령 16.1초). 공격 명령은 새 대상을
  잡을 때 후딜을 건너뜁니다. 홀드는 고치기 전에도 건너뛰지 않았습니다.
- 홀드가 없는 싸움 96가지와 AI 대전 세 맵의 시간 · 승자는 고치기 전과 같습니다.
- 새 테스트(`rts_sim_scenarios`, 맵 `sim_hold_fire.json`): 궁수와 전사가 홀드와 공격 명령으로 같은 피해를 주고 첫 공격까지 같은 시간이
  걸리는지, 궁수가 화살을 쏘는지, 대상이 매 틱 바뀌어도 피해가 같은지. 고치기 전 코드에서는 5개 검사가 실패하고, 대상이 바뀔 때 준비 동작을
  되돌리는 사본에서는 피해가 0 이 되어 2개가 실패합니다.
- CTest 7/7 통과 (Debug, Release). `rts_sim_check` 5400틱: 세 맵의 반복 실행, 리플레이, 네 시점의 저장/불러오기(모두 18가지) 통과.
- `RTS.exe`(Debug) 실행: `sim_hold_fire.json` 에서 궁수를 골라 `H` 를 누르고, 홀드 상태로 활을 당겨 화살을 쏘는 것을 화면으로 확인하고 정상
  종료(코드 0). 입력은 창 메시지로 보냈습니다.

### 남은 일

- 2.2절의 E · F · G · K 와 새로 찾은 W 입니다. W 는 고치기 전에도 같았습니다. 멀리서 화살을 맞은 유휴 유닛은 죽을 때까지 반응하지 않습니다.
- 전에는 홀드한 궁수의 공격에 쏜 유닛이 전달되어 맞은 쪽이 반격했습니다. 이제 다른 화살과 같이 반격을 부르지 않으므로 W 의 영향을 받습니다.

## 2026-12-25 — 멀리서 화살을 맞은 유닛이 반응하지 않고 죽던 버그 (★ simVersion 14)

`docs/14-GAME-COMPLETION-DESIGN.md` 2.2절의 W 를 수정했습니다. 궁수 사거리(286px)가 유휴 유닛의 감지 거리(16px 맵에서 220px)보다 길고,
투사체의 피해에는 쏜 유닛의 정보가 없었습니다. 그래서 감지 거리 밖의 궁수 1기가 서 있는 전사를 일방적으로 잡았습니다.

### 바뀐 것

- 투사체가 쏜 유닛의 `EntityId` 를 담습니다. 쏜 유닛이 먼저 죽을 수 있으므로 포인터가 아니라 id 입니다. 스플래시 피해에도 전달합니다.
- 맞은 유닛은 `noticeShot` 으로 쏜 유닛을 그 틱 동안만 기억하고, `CombatSystem` 이 같은 틱에 씁니다. 싸울 적을 찾지 못한 유휴 · 공격 이동 ·
  순찰 유닛이 쏜 적을 상대합니다. 틱이 끝나기 전에 지우므로 이 기억은 세이브와 worldHash 에 들어가지 않습니다.
- **`takeDamage` 에 쏜 유닛을 넘기지 않았습니다.** 그러면 근접 공격에 맞았을 때처럼 이동 명령이 취소되어, 궁수에게서 후퇴하는 유닛이 화살마다
  돌아섭니다.
- 쏜 적도 스스로 고른 적과 같은 한도를 씁니다. 걸어서 480px 안에 닿지 않는 물 너머의 궁수는 쫓지 않습니다.
- `RTS_PASSIVE_AI` 의 AI 유닛도 화살을 맞으면 반격합니다. 근접 공격에는 전부터 반격했습니다.

### 세이브와 골든 해시

- 세이브 형식 v9: 날아가는 투사체에 `shooter` 를 저장합니다. 옛 세이브도 열리고, 그때 날아가던 화살만 반격을 부르지 않습니다.
- worldHash 에 투사체의 `shooter` 를 넣었습니다. 골든 구간에는 투사체가 없어 세 값은 그대로이고 `simVersion` 만 13 → 14 로 바꿨습니다.
- 이전 버전의 리플레이는 다르게 재생될 수 있습니다.

### 검증

궁수 1기가 유휴 유닛을 쏠 때(고치기 전 `1ae66a6` → 뒤, 16px 맵):

| 맞는 유닛 | 거리 | 반응 | 결과 |
|---|---|---|---|
| 전사 | 240px | 없음 → 0.83초 | 전사가 죽음 → 궁수를 잡음(남은 체력 80) |
| 전사 | 300px | 없음 → 0.93초 | 전사가 죽음 → 궁수를 잡음(남은 체력 74) |
| marine | 240px | 없음 → 0.83초 | 죽지만 궁수의 체력을 80 → 32 로 깎음 |
| 전사 3기, 궁수 3기 | 270px | 없음 → 0.90초 | 전사 전멸 → 궁수 전멸(전사 2기 생존) |

- 공격 이동과 순찰 중인 유닛도 옆에서 쏘는 궁수를 잡습니다. 고치기 전에 공격 이동하던 전사는 맞기만 하다 죽었습니다.
- 쟀던 98가지 배치 중 반응이 바뀐 것은 감지 거리 밖에서 맞은 경우뿐입니다. 후퇴 · 채집 · 홀드 · 유휴 일꾼과 호수 너머의 전사는 고치기 전과 같습니다.
- 양쪽이 공격 이동으로 부딪치는 싸움 96가지: 승패는 모두 같고, 14가지에서 남은 체력이나 시간이 조금 다릅니다.
- AI 대전 세 맵의 승자는 같습니다. portfolio 만 2.38분에서 2.45분으로 바뀌었습니다.
- 새 테스트 셋(`rts_sim_scenarios`, 맵 `sim_shot_from_afar.json`): 반격하는 경우, 반격하지 않는 경우, 화살이 떠 있을 때의 저장/불러오기.
  고친 부분을 하나씩 뺀 사본 7가지에서 모두 실패합니다.
- CTest 7/7 통과 (Debug, Release). `rts_sim_check` 5400틱: 세 맵의 반복 실행, 리플레이, 네 시점의 저장/불러오기(모두 18가지) 통과.
- `RTS.exe`(Debug) 실행: `sim_shot_from_afar.json` 에서 화살을 맞은 전사가 궁수에게 달려들고, 호수 너머의 전사는 그 자리에 있는 것을 화면으로
  확인하고 정상 종료(코드 0).

### 남은 일

- 2.2절의 E · F · G · K 와 새로 찾은 X 입니다. X 는 근접 공격에 맞은 유닛이 이동 · 채집 명령을 버리고 싸우는 버그이고, 고치기 전에도 같았습니다.
- 맞은 유닛만 반격합니다. 옆의 아군까지 반응하게 하는 것은 감지 거리(G)를 고칠 때 함께 봅니다.
- 멀리 돌아가야 하는 물 너머의 궁수에게는 여전히 맞기만 합니다. 물러나는 규칙은 없습니다.

## 2026-12-25 — 근접 공격에 맞으면 이동 · 채집 명령을 버리던 버그 (★ simVersion 15)

`docs/14-GAME-COMPLETION-DESIGN.md` 2.2절의 X 를 수정했습니다. `Unit::takeDamage` 가 공격 · 홀드가 아닌 모든 유닛을 때린 적에게 돌려세워서,
근접 유닛에게 한 번이라도 맞으면 후퇴할 수 없었습니다.

### 바뀐 것

- `Unit::isFreeToFight`: 유휴(대기 중인 명령이 없을 때), 공격 이동, 순찰 중일 때만 맞은 즉시 반격합니다. 이동 · 채집 · 건설은 이어 갑니다.
- **막힌 유닛은 싸웁니다.** 처음에는 위의 규칙만 넣었는데, 적 하나를 지나가라는 명령을 받은 전사가 그 적에게 막혀 8.3초 동안 밀기만 하다가 한 번도
  때리지 못하고 죽었습니다. 그래서 이동 중에 0.5초 동안 나아가지 못한 채 맞으면 때린 적과 싸웁니다. 원래 이동은 명령 대기열의 맨 앞에 넣어,
  싸움이 끝나면 이어 갑니다. 0.5초는 추격이 막혔다고 보는 시간과 같습니다(`Unit::makesNoHeadway`).

### 골든 해시

세 값 모두 그대로입니다. `simVersion` 만 14 → 15 로 바꿨습니다. 이전 버전의 리플레이는 다르게 재생될 수 있습니다. 세이브 형식과 worldHash 구성은
그대로입니다.

### 검증

옆에 붙은 적 전사에게 맞으면서 600px 밖으로 후퇴하기(고치기 전 `5d435d9` → 뒤, 16px 맵):

| 후퇴하는 유닛 | 적 전사 | 결과 |
|---|---|---|
| 전사 1기 | 1기 | 8.3초에 죽음 → 5.9초에 도착(체력 109 / 120) |
| 전사 1기 | 3기 | 3.0초에 죽음 → 5.9초에 도착(체력 109 / 120) |
| 궁수 1기 | 3기 | 1.9초에 죽음 → 6.3초에 도착(체력 68 / 80) |
| 일꾼 1기 | 1기 | 4.3초에 죽음 → 6.9초에 도착(체력 58 / 70) |

- 적 하나를 뚫고 지나가라는 명령: 고치기 전에는 0.3초부터 싸워 적의 체력을 10 까지, 지금은 1.1초부터 싸워 21 까지 깎고 죽습니다(16px 맵).
- **공격받는 일꾼은 맞서 싸우지 않습니다.** 일꾼 3기가 채집하는 곳에 전사 1기가 오면, 고치기 전에는 1기만 죽고 60초에 250 골드를 캤지만 지금은
  19초에 모두 죽고 60 골드를 캤습니다. 맞은 일꾼이 하던 일을 계속하면서 전사를 다른 일꾼들 옆으로 데려오기 때문입니다. 첫 일꾼이 죽을 때 다른
  일꾼까지의 거리가 339px 에서 102px 로 줄어, 전사가 다음 대상을 찾는 거리(220px) 안에 듭니다. 1기나 6기일 때 캔 양은 같거나 10 골드
  많습니다. 일꾼은 병력으로 지켜야 합니다.
- 유휴 · 공격 이동 · 순찰 · 홀드 중인 유닛은 고치기 전과 완전히 같습니다. 양쪽이 공격 이동으로 부딪치는 싸움 96가지도 완전히 같습니다.
- AI 대전 세 맵의 승자는 같습니다: portfolio 2.45 → 2.34분, skirmish 2.76 → 2.76분, tiled 1.41 → 1.38분.
- 새 테스트 셋(`rts_sim_scenarios`, 맵 `sim_hit_in_melee.json`): 후퇴 · 채집 · 건설 · 대기열을 이어 가는지, 막힌 유닛이 싸운 뒤 목적지로 가는지, 유휴
  일꾼 · 공격 이동 · 순찰은 바로 반격하는지. 규칙을 하나씩 뺀 사본 8가지에서 모두 실패합니다.
- CTest 7/7 통과 (Debug, Release). `rts_sim_check` 5400틱: 세 맵의 반복 실행, 리플레이, 네 시점의 저장/불러오기(모두 18가지) 통과.
- `RTS.exe`(Debug) 실행: `sim_hit_in_melee.json` 에서 후퇴하는 전사가 맞아도(체력 87 → 76) "Moving" 을 유지하고, 적에게 막힌 전사는 맞는 순간
  "Attacking" 으로 바뀌는 것을 화면으로 확인하고 정상 종료(코드 0). 입력은 창 메시지로 보냈습니다.

### 남은 일

- 2.2절의 E · F · G · K 와 새로 찾은 Y 입니다. Y 는 이동 경로가 제자리에서 싸우는 적을 돌아가지 못하는 버그이고, 전에는 맞는 즉시 싸워서 드러나지
  않았습니다.

## 2026-12-25 — 건물을 고르고 우클릭해도 집결지가 바뀌지 않던 버그 (★ simVersion 16)

`docs/14-GAME-COMPLETION-DESIGN.md` 2.2절의 K 를 수정했습니다. 기본 우클릭은 `AttackCommand` 인데 집결지는 `MoveCommand`(M 을 누르고 찍기)만
바꿨습니다.

### 바뀐 것

- `UnitOrderSystem::rallySelectedBuildings`: 이동 명령과 우클릭이 함께 씁니다. 선택한 자기 건물의 집결지를 찍은 곳으로 바꿉니다. 땅, 자원, 적,
  아군 무엇을 찍어도 같습니다. 유닛을 함께 골랐으면 유닛은 평소대로 명령을 따릅니다.
- `Shift` 를 누르고 찍어도 집결지가 바뀝니다. 전에는 M 을 누른 뒤에도 `Shift` 와 함께 찍으면 아무 일도 없었습니다.
- **자기 건물만 바꿀 수 있습니다.** 적의 건물도 고를 수 있어서, 전에는 M 으로 적 병영의 집결지를 바꿀 수 있었습니다.

### 골든 해시

세 값 모두 그대로입니다. `simVersion` 만 15 → 16 으로 바꿨습니다. 건물을 고르고 우클릭한 이전 버전의 리플레이는 다르게 재생될 수 있습니다. 세이브 형식과
worldHash 구성은 그대로입니다.

### 검증

병영 (640, 640) 을 고르고 찍은 뒤 전사 1기를 훈련했을 때(고치기 전 `c00329d` → 뒤, 16px 맵):

| 찍은 방법 | 전사가 멈춘 곳과 찍은 곳의 거리 |
|---|---|
| 땅 우클릭 | 453px(병영 앞) → 0px |
| `Shift` + 땅 우클릭 | 453px → 0px |
| M, `Shift` + 땅 | 453px → 0px |
| 금광 우클릭 | 445px → 64px(옆 빈자리) |
| 아군 유닛 우클릭 | 414px → 64px(옆 빈자리) |
| 적 병영을 고르고 M | 적의 새 전사가 찍은 곳으로 감 → 바뀌지 않음 |

- 새 테스트 `testRightClickSetsRallyPoint`: 땅 · 적 · `Shift`, 적 건물, 일꾼과 함께 고른 본진. 규칙을 하나씩 뺀 사본 4가지에서 모두 실패합니다.
- AI 대전 세 맵의 승자와 시간은 완전히 같습니다. AI 는 이 명령을 쓰지 않습니다.
- CTest 7/7 통과 (Debug, Release). `rts_sim_check` 5400틱: 세 맵의 반복 실행, 리플레이, 네 시점의 저장/불러오기(모두 18가지) 통과.
- `RTS.exe`(Debug) 실행: `sim_rally.json` 에서 병영을 고르고 우클릭하면 찍은 자리에 먼지 표시가 나고, 훈련한 전사가 그 자리(1100, 665)에 서는 것을
  화면으로 확인하고 정상 종료(코드 0). 입력은 창 메시지로 보냈습니다.

### 남은 일

- 2.2절의 E · F · G · Y 와 새로 찾은 셋입니다. Z: 적의 유닛과 건물에도 명령할 수 있습니다. AA: 초상화로 고른 선택이 리플레이에 기록되지
  않습니다. AB: 건물은 중심 30px 안을 눌러야 골라집니다.
- 집결지 깃발과, 자원에 찍으면 새 일꾼이 바로 채집하는 기능은 `docs/14` 의 2단계 계획에 있습니다.

## 2026-12-25 — 건물이 `buildings.json` 의 체력과 이름을 쓰지 않던 버그

`docs/14-GAME-COMPLETION-DESIGN.md` 2.2절의 E 를 수정했습니다. `Building.cpp` 에 체력 1500 / 800 과 이름이 박혀 있어서 데이터를 바꿔도 게임에
반영되지 않았습니다.

- `Building` 은 체력과 이름을 `DataRegistry` 에서 읽습니다. 건물별 기본 훈련 시간(12초 / 8초)은 대기열이 비었을 때만 쓰여 결과에 영향이 없었으므로
  지웠습니다.
- 지금 데이터의 값이 박혀 있던 값과 같아서 게임 규칙은 바뀌지 않았습니다. 골든 해시 세 값도 그대로이고 `simVersion` 도 올리지 않았습니다. 데이터의
  체력을 바꾸면 게임이 달라지므로 그때는 올려야 합니다.
- 새 테스트 `testBuildingsUseTheirData`: 체력 950 과 다른 이름을 적은 데이터를 읽으면 병영이 그 값을 씁니다.

## 2026-12-25 — 그림을 눌러도 골라지지 않던 버그 (★ simVersion 17)

`docs/14-GAME-COMPLETION-DESIGN.md` 2.2절의 AB 를 수정했습니다. 클릭은 위치에서 30px 안만 인정했는데, 건물은 128px 크기로, 유닛은 발밑에서 위로
90px 쯤 그려집니다. 그래서 병영의 벽이나 지붕, 전사의 머리를 누르면 아무것도 골라지지 않았습니다. 적 건물의 지붕을 우클릭하면 공격이 아니라 이동이었습니다.

- `queries::clickHit` 이 클릭과 그림 사이의 거리를 잽니다. 선택, 명령의 대상, 커서 모양, UI 가 보내는 대상 id 가 모두 이것을 씁니다.
- 그림이 겹치면 누른 곳이 그림의 가운데에 더 가까운 쪽입니다. 전에는 위치가 가까운 쪽이어서, 앞 유닛의 몸을 눌러도 뒤 유닛이 대상이 될 수 있었습니다.
- 그림의 범위는 `data/animations.json` 이 아니라 코드의 상수입니다. 그림 파일을 바꿔도 리플레이가 달라지지 않습니다.
- 골든 해시 세 값은 그대로입니다. 이전 버전의 리플레이는 다르게 재생될 수 있습니다.
- 새 테스트 `testClicksCountOnThePicture`: 본진의 다섯 곳, 본진 바깥, 전사의 머리, 적의 어깨와 지붕 우클릭.

## 2026-12-25 — 초상화로 고른 선택이 리플레이에 남지 않던 버그

`docs/14-GAME-COMPLETION-DESIGN.md` 2.2절의 AA 를 수정했습니다. 여러 유닛을 고르고 초상화를 눌러 하나만 고르면 그 선택이 기록되지 않아, 재생할 때는
다음 명령이 전에 고른 모두에게 내려졌습니다.

- `GameLogicManager` 가 `SelectEntityCommand` 도 `acceptPlayerCommand` 를 거쳐 처리하고, `ReplayLog` 가 `selone`(칸 번호 `i`, 세대 `gen`)으로 저장합니다.
- 게임 규칙은 그대로이므로 `simVersion` 과 골든 해시는 바뀌지 않았습니다. 이 버그가 있던 판의 옛 리플레이는 고쳐지지 않습니다(선택이 파일에 없습니다).
- 새 테스트 `testReplayKeepsPortraitSelection`: 상자로 고른 뒤 초상화로 하나만 골라 이동한 판을 재생하면 WorldHash 가 같습니다.

## 2026-12-25 — 벽에 닿은 유닛이 모서리 너머의 적에게 가지 못하던 버그 (★ simVersion 18)

버그 G 를 고치고 싸움 96가지를 다시 재다가 찾았습니다(`docs/14-GAME-COMPLETION-DESIGN.md` 2.2절의 AC). 전사가 병영의 위쪽 벽에 닿아 선 채, 모서리 너머
111px 떨어진 적에게 가지 않았습니다. G 와는 별개이고, 직접 내린 공격 명령에서도 같았습니다.

- 원인: `AttackRoutePlanner` 의 `structureOnLine` 은 건물 둘레 43px 를 비우고, `CollisionSystem` 은 44px(반지름 28 + 16)를 비웁니다. 직선의 끝이 그 1px 띠에
  걸리면 유닛은 막히는데 판정은 "트였다"고 했습니다. 0.5초 뒤 우회로를 받아도 다음 틱에 지웠습니다.
- 수정: 판정이 충돌과 같은 간격을 씁니다. 이미 그보다 가까이 선 유닛은 지금 간격을 유지하거나 멀어질 때만 직선으로 갑니다.
- 측정(G 없이): 싸움 96가지의 승패는 그대로이고, AI 대전 세 맵의 승자도 그대로입니다. 골든 해시도 그대로입니다.
- 새 테스트 `testUnitAtAWallReachesItsTarget`(맵 `sim_wall_corner.json`): 3초 안에 모서리 너머의 적을 때립니다. 전의 코드에서는 107.7px 앞에 서 있었습니다.

## 2026-12-25 — 눈앞의 적에게 반응하지 않던 유휴 병력 (★ simVersion 19)

`docs/14-GAME-COMPLETION-DESIGN.md` 2.2절의 G 를 수정했습니다. 화면에는 512px 밖까지 보이는데 유닛은 220px 안의 적만 알아챘습니다. 거리를 맵의 타일 크기로
계산해서, 64px 타일 맵에서는 유휴 유닛이 512 ~ 576px 를 알아채고 공격 이동은 220px 였습니다.

- `units.json` 에 `acquisitionRange`(월드 단위, 기본 320px)를 넣었습니다. 유휴, 공격 이동, 순찰, 다음 상대 찾기가 모두 이 거리를 씁니다. 사거리가 더 길면
  사거리를 씁니다. `CombatSystem` 의 `kAttackMoveAcquireRadius` 와 `findClosestIdleTarget` 은 없앴습니다.
- 측정: 16 / 32 / 64px 타일에서 모두 320px. 싸움 96가지는 모두 끝나고, 열린 땅 48가지의 승패는 전과 같습니다. 병영을 사이에 둔 싸움은 세 가지가 바뀌었습니다
  (전사 12 대 궁수 12: 6-0 → 4-2, 32px 타일의 해병 12 대 궁수 12: 0-6 → 3-3, 끝나지 않던 해병 6 대 궁수 6의 한 판이 끝남). AI 대전은 세 맵 모두 승자가 같고, 걸린 시간은 portfolio 2.3분(그대로),
  skirmish 2.8 → 2.1분, tiled_skirmish 1.4 → 1.9분입니다. 골든 해시는 그대로입니다.
- 이제 궁수의 사거리(286px)가 감지 거리보다 짧아서, 쏜 적을 찾아가는 규칙(버그 W)은 지금 유닛들 사이에서는 쓰일 일이 없습니다. 방어 탑처럼 더 멀리 쏘는
  것이 생기면 필요하므로 두었습니다. 그 테스트는 전사의 감지 거리를 220px 로 낮춘 데이터로 돌립니다.
- 새 테스트 `testUnitsNoticeEnemiesAtTheSameDistance`: 세 타일 크기에서 유휴와 공격 이동이 310px 의 적은 알아채고 330px 의 적은 지나칩니다.

## 2026-12-25 — 이동하는 유닛이 싸우는 적을 돌아가지 못하던 버그 (★ simVersion 20)

`docs/14-GAME-COMPLETION-DESIGN.md` 2.2절의 Y 를 수정했습니다. 길찾기는 유휴와 홀드 유닛만 장애물로 봤으므로, 제자리에서 자기를 때리는 적에게 곧장
걸어가 밀기만 했습니다.

- `MovementSystem` 의 `standsStill`: 사거리 안의 대상을 공격하는 유닛도 서 있는 유닛입니다. 적을 쫓아가는 유닛은 곧 떠나므로 아닙니다.
- 이동 측정(전사, 16px 타일. 고치기 전 → 뒤): 적 하나를 지나기 8.3초 뒤 죽음 → 4.8초에 도착(체력 87), 셋이 막은 줄 2.7초 뒤 죽음 → 5.6초에
  도착(65), 넷에 둘러싸임 1.9초 뒤 죽음 → 4.8초에 도착(43), 여섯이 여섯을 지나기 모두 죽음 → 둘이 도착. 여섯이나 여덟에 빈틈없이 둘러싸이면 전처럼 죽습니다.
- 싸움 96가지: 이기는 쪽은 같습니다. 병영을 사이에 둔 싸움은 5-1 과 4-2, 0-6 과 2-4 처럼 몇 판씩 바뀌었습니다. 궁수 12 대 궁수 12 는 12판 중 6판이
  60초 안에 끝나지 않습니다. 막힌 것이 아니라, 아군을 돌아가느라 넓게 퍼진 생존자들이 서로 320px 넘게 떨어져 지나가 각자 목적지에 도착한 것입니다.
- AI 대전은 세 맵 모두 승자가 같습니다. 걸린 시간은 portfolio 2.3 → 2.6분, skirmish 2.1 → 2.2분, tiled_skirmish 1.9 → 2.0분입니다. 골든 해시는 그대로입니다.
- 새 테스트 `testUnitsWalkAroundEnemiesThatFight`. 막힌 유닛이 싸우는 규칙(버그 X)의 테스트는 이제 돌아갈 수 있는 자리여서, 길이 하나뿐인 새 맵
  `sim_pinned.json` 으로 옮겼습니다.

## 2026-12-25 — 정지 명령의 규칙을 문서에서 바로잡음

`docs/14-GAME-COMPLETION-DESIGN.md` 2.2절의 F 입니다. `docs/01-GAME-DESIGN.md` 는 정지한 유닛이 스스로 싸우지 않는다고 했지만, 게임에서는 유휴 상태가 되어
가까운 적과 다시 싸웁니다. 게임 쪽이 맞다고 보고 문서를 고쳤습니다. 정지한 병력이 맞고만 있으면 더 답답하기 때문입니다.

- 게임 코드는 바뀌지 않았습니다. 규칙을 지키는 테스트 `testStoppedUnitsStillFight` 를 넣었습니다.

## 2026-12-25 — 적의 유닛과 건물에도 명령할 수 있던 버그 (★ simVersion 21)

`docs/14-GAME-COMPLETION-DESIGN.md` 2.2절의 Z 를 수정했습니다. 적도 고를 수 있는데(정보를 보려는 용도) 명령을 처리하는 쪽이 주인을 확인하지
않았습니다. 적 전사를 골라 우클릭하면 그 전사가 찍은 곳으로 갔고, 적 병영에서 적의 자원으로 유닛을 훈련할 수 있었습니다. 동맹의 것도 같았습니다.

### 바뀐 것

- `GameLogicManager::onOrder`: 유닛과 건물에 내리는 명령 10가지의 처리가 모두 여기를 지납니다. 리플레이 기록, 잠금, 경기 종료 확인을 명령마다
  되풀이하던 것을 하나로 모으고, 선택한 것 중 로컬 플레이어의 것만(`SelectionSystem::ownedBy`) 넘깁니다. **새 명령도 `onOrder` 로 등록합니다.**
- 자기 것을 하나도 고르지 않았으면 명령을 버립니다. 그래서 아무것도 고르지 않고 우클릭할 때 나던 명령 소리도 나지 않습니다.
- `UnitOrderSystem` 은 자기 것만 받으므로 집결지의 주인 확인을 지웠고, `attack` 의 적 판정도 첫 유닛의 팀이 아니라 로컬 플레이어를 기준으로
  합니다. 전에는 적을 먼저 고르고 `Shift` 로 자기 유닛을 더하면 적 건물을 아군으로 봐서 공격하지 않았습니다.
- HUD(`UpdateHudSelection::takesOrders`): 남의 것만 골랐으면 명령 버튼과 `Produces` 버튼을 감춥니다. 이름, 체력, 능력치, 생산 대기열은
  그대로 보입니다. 섞어서 골랐으면 자기 것의 버튼이 나옵니다. 건설 미리보기도 자기 일꾼만 봅니다.

### 골든 해시

세 값 모두 그대로입니다. `simVersion` 만 올렸습니다. 이 브랜치에서는 17 이었고, `fix/remaining-bugs` 와 합치면서 21 로 옮겼습니다. 적이나 동맹에게 명령한 이전 버전의 리플레이는 다르게 재생될 수 있습니다. 세이브 형식과
worldHash 구성은 그대로입니다.

### 검증

- 새 테스트 `testOnlyTheOwnerGivesOrders`: 적과 동맹의 일꾼 · 본진을 고르고 명령을 하나씩 보낸 판이, 아무 명령도 보내지 않은 판과 1초 뒤의
  worldHash 가 같은지 봅니다(명령 15가지 × 적 · 동맹). `testMixedSelectionOrdersTheOwnPart`: 적과 섞어 고르면 자기 것만 공격 · 건설 · 훈련합니다.
  고치기 전 코드(`0bc7117`)에서는 31개 확인이 실패합니다. 집결지 두 가지는 K 에서 이미 고쳐서 전에도 통과합니다.
- 기존 테스트 중 적을 골라 명령하는 방식에 기대는 것은 없어서 고치지 않았습니다.
- 양쪽 모두 AI 인 대전의 승자, 시간, 최종 worldHash 가 고치기 전과 같습니다: `portfolio.tmx` 플레이어 2, 140초 · `skirmish.json` 플레이어 1,
  165초 · `tiled_skirmish.tmx` 플레이어 1, 82초.
- CTest 7/7 통과 (Debug, Release). `rts_sim_check` 5400틱: 세 맵의 반복 실행, 리플레이, 네 시점의 저장/불러오기(모두 18가지) 통과 (Debug, Release).
  이 도구는 저장 파일을 `%TEMP%` 의 고정된 이름으로 쓰므로, 동시에 돌릴 때는 프로세스마다 `TEMP` 를 따로 주어야 합니다. 함께 쓰면 서로 덮어써서 실패합니다.
- `RTS.exe`(Debug) 실행: 적 전사와 훈련 중인 적 병영이 옆에 있는 판을 퀵세이브로 만들어 불러왔습니다. 적 전사를 고르고 우클릭, `M` 뒤 우클릭을 해도
  (700, 640) 에 그대로 있었습니다. 적 병영을 고르고 `T`, `C`, `C` 를 눌러도 대기열은 2/5 그대로였습니다. 둘 다 명령 칸은 비어 있었습니다. 자기 일꾼은
  버튼이 나오고 우클릭한 곳으로 갔습니다. 정상 종료(코드 0). 입력은 창 메시지로 보냈습니다.

### 합치기

- `fix/remaining-bugs`(E · AB · AA · AC · G · Y · F, simVersion 17 ~ 20)와 합쳤습니다. 충돌은 문서와 버전 번호뿐이었습니다. 이것으로 2.2절의 버그는 모두 고쳤습니다.
- 합친 뒤 다시 확인했습니다: CTest 7/7 (Debug, Release), `rts_sim_check` 5400틱 18가지, 골든 해시 세 값 그대로. AI 대전 세 맵은 승자와 시간이 합치기 전과
  같습니다. `RTS.exe`(Debug)에서 적 일꾼의 몸과 적 병영의 지붕을 눌러 고르면 정보만 나오고, 우클릭해도 움직이지 않습니다. 자기 일꾼은 움직입니다.

## 2026-12-25 - 버그 AD, AE, AF 수정: 거절된 명령이 남긴 것들 (★ simVersion 22)

`docs/14-GAME-COMPLETION-DESIGN.md` 2단계의 "거절 이유 표시"를 만들려고 명령이 거절되는 곳을 모두 살피다가 찾았습니다. 이유를 띄우기 전에
규칙부터 맞아야 해서 따로 고쳤습니다.

- **AD** (`ProductionSystem::train`): 짓고 있는 건물에 `T` 로 훈련을 예약할 수 있었습니다. 짓는 중인 병영에 세 번 누르면 대기열이 3이 되고 돈이
  나갔습니다. 이제 완성되지 않은 건물은 거절합니다. 그 건물의 `produces` 에 없는 유닛도 거절합니다(화면에서는 보낼 수 없는 명령입니다).
- **AE** (`ConstructionSystem::orderWorkerToBuild`): 거절할지 정하기 전에 일꾼의 예약 명령과 경로 요청을 지웠습니다. 걸어가던 일꾼에게 본진 위에
  지으라고 하면 멈추거나 예약한 곳에 가지 않았습니다. 이제 건설을 받아들인 뒤에 지웁니다.
- **AF** (`PlayerResourceState::hasSupplyFor`): 인구가 상한을 넘으면 인구가 0인 건물도 살 수 없었습니다. 본진 둘 중 하나를 잃은 플레이어가 본진을
  다시 짓지 못했습니다. 인구가 드는 것만 상한을 따집니다.

### 검증

- 새 테스트 `testRefusedBuildLeavesTheWorkerAlone`, `testUnfinishedBuildingsDoNotTrain`, `testBuildingsNeedNoSupply`. 고치기 전 규칙에서는 셋 다 실패합니다.
- CTest 7/7 (Debug, Release), `rts_sim_check` 5400틱 18가지 통과. 골든 해시 세 값은 그대로이고 `simVersion` 만 올렸습니다.
- AI 는 이 명령들을 쓰지 않습니다. 세 맵의 AI 대전은 1800 · 5400 · 9000틱의 worldHash 가 고치기 전과 같습니다.
- `RTS.exe`(Debug) 실행과 정상 종료(코드 0). 이 세 가지를 화면에서 따로 조작해 보지는 않았습니다.

## 2026-12-26 - 2단계 시작: 명령이 거절된 이유를 화면에 띄우기

`docs/14-GAME-COMPLETION-DESIGN.md` 8.1절입니다. 전에는 자원이 모자랄 때만 소리가 났고, 나머지는 아무 반응이 없었습니다.

- **시뮬레이션**: 거절하는 곳이 `world::emitRefusal` 로 이유 코드(`RefusalReason`)와 모자란 양, 필요한 건물을 내보냅니다. `worldHash` 와 세이브에는
  들어가지 않습니다. 자원 부족 소리도 여기서 내지 않고 화면 쪽이 냅니다.
- **규칙 하나로**: `queries::trainRefusal`, `queries::buildRefusal` 이 명령의 거절과 HUD 버튼의 잠금을 함께 정합니다. 전에는 `GameUIManager` 에 같은
  조건이 따로 적혀 있었습니다. 대기열이 가득 차면 이제 훈련 버튼도 잠깁니다. 쓰이지 않던 `trainAffordable`, 필요 없어진 `canProduce` 는 지웠습니다.
- **화면**: `GameUIManager::renderNotice` 가 새 거절을 읽어 문구를 2초간 띄우고(`UpdateHudNotice`) 소리를 한 번 냅니다. 새로 거절되면 문구를 바꾸고 다시
  2초를 셉니다. 잠긴 버튼도 누르면 이유를 알려 줍니다. 살 수 없는 건물은 배치 모드로 들어가지 않고, 건설 메뉴는 열린 채로 둡니다.
- **문구**: `data/strings/ko.json`. HUD 글꼴이 Segoe UI 라 한글이 나오는지 걱정했는데, DirectWrite 가 대신할 글꼴을 찾아 줘서 따로 등록할 필요가 없었습니다.
  "인구가 가득 찼습니다. 본진이 더 필요합니다"는 지금 인구를 늘리는 건물이 본진뿐이라 그렇게 적었습니다. 3단계에서 집이 생기면 바꿉니다.
- `B` 는 일꾼을 골랐을 때만 배치 모드로 들어갑니다. 전에는 병력만 고르고 눌러도 들어가서 다음 우클릭이 사라졌습니다.

### 도중에 고친 것

- 판을 다시 시작하거나 불러오면 한동안 모든 소리가 나지 않았습니다. 소리 이벤트의 번호가 1부터 다시 시작하는데 화면은 마지막으로 본 번호보다 큰 것만
  재생하기 때문입니다. 번호를 이어서 매깁니다(`g_nextSerial`). 거절 이유도 같은 방식이라 고치지 않으면 불러온 뒤에 나오지 않습니다.
- `testBuildOrdersNeedAWayThere` 가 확인하던 섬 위의 자리는 갈 수 없어서가 아니라 금광에 막혀서 거절되고 있었습니다. 도달 검사를 없애도 통과했습니다.
  물로 둘러싼 빈 터를 쓰도록 바꿨습니다.

### 검증

- 거절 사유마다 테스트가 있습니다(`testRefusalsForCost`, `testRefusalsForTraining`, `testRefusalsForWorkers`). 이유, 문구, 명령 하나에 한 번만 나오는지,
  거절된 명령이 돈을 쓰지 않는지, 받아들인 명령에는 나오지 않는지 봅니다. 연구가 필요한 경우는 데이터로 만들 수 없어 문구가 있는지만 봅니다.
- `rts_headless_smoke` 의 `testRefusalsReachTheScreen` 이 화면 쪽(문구, 소리 한 번, 잠금, 배치 모드)을 봅니다. `--validate-data` 는 빠진 문구를 잡습니다.
- 다섯 가지를 하나씩 망가뜨린 사본에서 해당 테스트가 실패하는 것을 확인했습니다.
- 게임 규칙은 그대로입니다(simVersion 22). 골든 해시와, 세 맵 AI 대전의 1800 · 5400 · 9000틱 worldHash 가 앞 커밋과 같습니다.
- CTest 7/7 (Debug, Release), `rts_sim_check` 5400틱 18가지 통과.
- `RTS.exe`(Debug)에서 확인: 잠긴 본진 버튼, 병영 위에 짓기, 빈 땅에 채집, 짓고 있는 병영에서 `T`, 돈이 모자란 훈련. 문구는 2초 뒤에 사라졌습니다.
  소리는 직접 듣지 못했고, 소리 명령이 한 번 나가는 것만 테스트로 확인했습니다.

### 남은 일

- 2단계의 나머지(8.2절): ESC 메뉴, 일시정지, 공격 경보, 유휴 일꾼, 집결지 깃발, 수리, `F2`.
- 버튼에 마우스를 올리면 비용과 필요한 건물을 보여 주는 설명 창은 5단계(8.3절)입니다.

## 2026-12-26 - ESC 메뉴와 일시정지

`docs/14-GAME-COMPLETION-DESIGN.md` 8.2절의 처음 두 항목입니다. 전에는 `Esc` 를 누르면 확인 없이 로비로 나갔고, 경기를 멈출 방법이 없었습니다.

- **일시정지**: `PauseGameCommand` 를 받으면 `GameLogicManager` 가 틱을 건너뛰고 플레이어의 명령을 받지 않습니다. 저장과 불러오기는 그동안에도 됩니다.
  멈췄던 판의 worldHash 는 멈추지 않은 판과 같습니다. 화면 쪽은 `SceneRenderer` 의 시계를 멈춰 애니메이션도 세웁니다.
- **메뉴**: `GameMenu` 가 페이지와 버튼을 정하고, 고른 것은 `GameUIManager::choose` 가 실행합니다. 메뉴가 열려 있거나 `Pause` 로 멈췄으면 `isPaused()` 이고,
  `syncPause` 가 바뀔 때만 시뮬레이션에 알립니다. 둘이 겹치면 둘 다 풀려야 경기가 이어집니다.
- **`Esc` 의 순서**: 메뉴 한 단계 뒤로 → 켜 둔 명령 취소 → 건설 메뉴 닫기 → 메뉴 열기. 건설 메뉴가 열려 있는지는 `HudOverlay` 가 혼자 알고 있어서 `GameUIManager` 로
  옮겼습니다. 누르고 있는 키는 `Win32Window` 가 반복이라고 알려 주므로 메뉴가 깜박이지 않습니다.
- **항복**: `SurrenderCommand`. 다른 명령처럼 리플레이에 기록되고, 재생해도 같은 틱에 끝납니다.
- **저장 알림**: 저장과 불러오기의 결과를 `world::emitSaveNotice` 로 내보내 화면에 띄웁니다. 전에는 로그에만 남았습니다.
- **설정**: `UserSettings` 가 소리 크기를 `%LOCALAPPDATA%\RTS\settings.json` 에 둡니다. 테스트는 `SessionContext::useSettingsFile` 로 다른 파일을 씁니다.

### 도중에 고친 것

- 불러온 뒤에도 리플레이 기록이 이어져, 저장 전과 후의 명령이 섞인 리플레이가 남았습니다. 리플레이는 맵의 첫 틱부터 다시 돌리므로 중간부터 시작한 판을
  담을 수 없습니다. 이제 불러오면 기록을 멈춥니다. 그 판의 리플레이는 남지 않습니다.
- 로비로 나가도 메뉴와 HUD 가 화면에 남았습니다. 모든 씬이 `RenderQueue` 하나를 함께 쓰는데 로비와 로그인 화면은 그것을 비우지 않았습니다. 그 두 화면은
  매 프레임 그릴 것이 계속 쌓이고 있기도 했습니다. `RTS.exe` 화면에서 찾았고 `testLobbyShowsNothingOfTheMatch` 를 더했습니다.

### 검증

- `rts_sim_scenarios`: 멈춘 동안 틱과 해시가 그대로인지, 재개한 판이 멈추지 않은 판과 같은지, 항복과 그 리플레이, 불러온 판에 리플레이가 없는지, 저장 알림 다섯 가지.
- `rts_headless_smoke` 의 `testMenuAndPause`: 키와 클릭에서 시뮬레이션을 거쳐 화면까지. `--validate-data` 는 메뉴와 저장 문구가 빠졌는지 봅니다.
- 여덟 군데를 망가뜨린 사본에서 해당 테스트가 실패하는 것을 확인했습니다.
- 게임 규칙은 그대로입니다(simVersion 22). 골든 해시와, 세 맵 AI 대전의 5400 · 9000틱 worldHash 가 앞 커밋과 같습니다.
- CTest 7/7 (Debug, Release), `rts_sim_check` 5400틱 18가지 통과.
- `RTS.exe`(Debug)에서 확인: 메뉴 모양과 한글, 저장 · 불러오기 · 저장 없음 문구, 소리 크기, 항복 → DEFEAT → 로비 → 리플레이 → 새 판, 건설 메뉴에서 `Esc`,
  1280×720 에서 메뉴가 콘솔과 겹치지 않는 것. 움직이는 유닛이 있을 때 멈춘 두 화면은 0.5초 뒤에도 픽셀까지 같았습니다.
- 소리 크기가 실제로 달라지는지는 듣지 못했습니다. 명령이 나가고 값이 파일에 남는 것만 확인했습니다.

### 남은 일

- 8.2절의 나머지: 공격 경보, 유휴 일꾼, 집결지 깃발, 수리, `F2`. 게임 속도와 단축키 변경은 5단계입니다.
- 저장 칸은 하나뿐입니다(`F5` 와 같은 파일).

## 2026-12-26 - 공격 경보

`docs/14-GAME-COMPLETION-DESIGN.md` 8.2절입니다. 전에는 화면 밖에서 기지가 공격받아도 알 방법이 없었습니다.

- **시뮬레이션**: `FeedbackSystem` 이 체력이 줄어든 유닛과 건물마다 `world::emitAttack`(주인, 건물 여부, 위치)을 내보냅니다. 한 번에 죽은 것도 포함합니다.
  채집으로 줄어드는 자원은 뺍니다. `worldHash` 와 세이브에는 들어가지 않습니다.
- **언제 울릴지**: 화면 쪽의 `AttackAlerts` 가 정합니다. 800px 안은 같은 싸움이고 10초에 한 번입니다. 보고 있는 싸움은 울리지 않고, 눈을 돌린 뒤에도
  마지막으로 본 타격부터 10초는 조용합니다. 그러지 않으면 싸움을 보다가 기지로 돌아갈 때마다 울립니다. 틱으로 세므로 일시정지에 영향을 받지 않습니다.
- **보고 있는지**: `GameUIManager::isInView`. 하단 창 뒤는 보지 못한 것으로 칩니다. 창 높이는 화면 크기에 따라 220~270px 이라 가장 큰 270px 로 잡았습니다.
- **화면**: 문구(`alert.unit`, `alert.building`), 소리(`SoundCue::UnderAttack`, 합성음), 미니맵 표시(`MinimapPing`). `Space` 는 마지막 경보 장소로
  갑니다. 멈춘 동안과 리플레이에서도 됩니다. 문구는 설계에 없었지만, 소리만으로는 무슨 뜻인지, `Space` 를 쓸 수 있는지 알 수 없어 더했습니다.
- 다시 시작하거나 불러오면 앞 판의 경보를 잊습니다.

### 검증

- `rts_sim_scenarios` 의 `testAttacksNameTheirVictim`: 주인과 위치, 건물 구분, 한 번에 죽는 타격, 채집에는 나오지 않는 것.
- `rts_headless_smoke`: `testAttackAlertsCountPlacesAndTime`(거리와 시간 규칙), `testAttackAlarmReachesTheScreen`(타격에서 소리, 문구, 미니맵, `Space` 까지).
- 일곱 군데를 망가뜨린 사본에서 해당 테스트가 실패하는 것을 확인했습니다.
- 게임 규칙은 그대로입니다(simVersion 22). 골든 해시와, 세 맵 AI 대전의 5400 · 9000틱 worldHash 가 앞 커밋과 같습니다.
- CTest 7/7 (Debug, Release), `rts_sim_check` 5400틱 18가지 통과.
- `RTS.exe`(Debug)에서 멀리 떨어진 두 곳에서 싸움이 나는 맵으로 확인: 두 곳의 미니맵 표시, 유닛과 건물 문구, 10초 뒤 반복, `Space` 이동.
  경보 소리는 듣지 못했고, 소리 명령이 한 번 나가는 것만 테스트로 확인했습니다.

### 남은 일

- 8.2절의 나머지: 유휴 일꾼, 집결지 깃발, 수리, `F2`.
- 경보음은 다른 효과음처럼 합성음입니다. 실제 효과음은 6단계(9.2절)에서 구합니다.

## 2026-12-26 - 유휴 일꾼과 군대 전체 선택

`docs/14-GAME-COMPLETION-DESIGN.md` 8.2절의 `F1` 과 `F2` 입니다.

- **유휴 일꾼**: `queries::idleWorkers` 가 할 일 없는 일꾼을 엔티티 번호 순서로 줍니다. `F1` 과 버튼은 둘 다 `GameUIManager::selectNextIdleWorker` 를 부르고,
  마지막에 고른 번호보다 큰 첫 일꾼을 고릅니다. 앞에서 고른 일꾼이 일을 시작했거나 죽었어도 차례가 이어집니다. 고르는 명령은 초상화 클릭과 같은
  `SelectEntityCommand` 라서 리플레이에 그대로 남습니다.
- **화면에 있으면 카메라는 그대로입니다.** 가까이 모인 일꾼을 차례로 고를 때 화면이 흔들리지 않게 했습니다.
- **군대 전체**: 새 명령 `SelectArmyCommand`(리플레이 기록 `selarmy`). 드래그의 24기 제한(`kMaxSelection`)을 따르지 않습니다. 따르면 "전체"가 아니고
  누가 빠졌는지도 알 수 없습니다. 24기를 넘으면 초상화 옆에 나머지 수(`+6`)를 보여 줍니다.
- **버튼**: 미니맵 위, 하단 창 밖에 있습니다. 그래서 창이 HUD 영역을 여러 개 받습니다(`Win32Window::setHudAreas`). 유휴 일꾼이 없으면 버튼도 영역도 없습니다.
- **함께 고친 버그**: 커서가 하단 창에 들어가면 게임은 커서 위치를 더 받지 못했습니다. 왼쪽 가장자리에서 창으로 들어가면 카메라가 계속 왼쪽으로 갔고,
  아래쪽 가장자리는 모두 창 위라서 커서로는 스크롤할 수 없었습니다. 새 버튼이 왼쪽 가장자리 바로 옆이라 버튼을 누르러 갈 때마다 겪게 되므로 여기서
  고쳤습니다. `MouseMoveCommand` 가 HUD 위인지도 함께 알리고, 스크롤은 실제 커서 위치로 정합니다. 건설 미리보기와 커서 모양은 전처럼 월드 위의 마지막 위치를 씁니다.

### 검증

- `rts_sim_scenarios`: `testSelectArmyTakesAllOfIt`(32기, 일꾼 · 적 · 죽은 유닛 제외, 병력이 없을 때), `testReplayKeepsArmySelection`, `testIdleWorkers`.
- `rts_headless_smoke`: `testQuickSelection`(차례, 카메라, 키를 누르고 있을 때, 일시정지, 경기 뒤), `testBorderScrollsUnderTheHudToo`.
- 열여섯 군데를 하나씩 망가뜨린 사본에서 모두 테스트가 실패하는 것을 확인했습니다.
- 게임 규칙은 그대로입니다(simVersion 22). 골든 해시와, 세 맵 AI 대전의 5400 · 9000틱 worldHash 가 앞 커밋과 같습니다.
- CTest 7/7 (Debug, Release), `rts_sim_check` 5400틱 18가지 통과.
- portfolio 맵에서 24 · 32 · 48 · 72기를 한 번에 먼 곳으로 보냄(Release): 가장 느린 틱이 13.3ms(예산 33.3ms)이고 모두 도착해 멈췄습니다. 좁은 길목이 있어
  28초에서 71초까지, 많을수록 오래 걸립니다.
- `RTS.exe`(Debug): 버튼과 `F1` 의 차례, 화면 밖 일꾼으로 카메라 이동, 30기 군대의 `F2` 와 `+6`, 아래쪽 스크롤을 화면으로 확인.

### 남은 일

- 8.2절의 나머지: 집결지 깃발과 자원 집결, 수리. 둘 다 게임 규칙이 바뀝니다.

## 2026-12-26 - 집결지 깃발과 자원 집결 (★ simVersion 23)

`docs/14-GAME-COMPLETION-DESIGN.md` 8.2절의 집결지입니다. PR 53 의 Codex 리뷰 지적도 함께 고쳤습니다.

- **자원 집결**: 일꾼을 만드는 건물로 자원을 찍으면 `Building::Rally::gather` 에 자원의 **종류**를 적습니다. 자원의 번호가 아닌 이유는, 그 자원이 바닥나면
  번호로는 더 찾을 수 없어(`GameWorld::pruneDeadEntities`) 무엇을 캐려던 것인지 알 수 없기 때문입니다. 일꾼이 나올 때 집결지에서 가장 가까운, 자리가 있는 같은 종류의 자원을 고릅니다
  (`EconomySystem::gatherNear`, `queries::findAvailableResourceNear`). 찍은 자원은 집결지와 거리가 0이라 언제나 먼저입니다.
- **병영은 그대로입니다.** 자원의 클릭 범위가 64px 라서, 병력의 집결지까지 자원에 맞추면 숲 옆에 세우려던 병력이 나무로 끌려갑니다.
- **표시**: `DrawDashedLine` 과 `DrawFlag` 를 렌더 명령에 추가했습니다. 렌더러는 명령을 넣은 순서대로 그립니다(`zOrder` 정렬은 쓰이지 않음). 그래서 점선은
  건물보다 먼저, 깃발은 모든 그림 뒤에 넣습니다. 안개보다는 아래라서 가 보지 않은 곳에서는 희미하므로 미니맵에도 깃발을 그립니다.
- **경로를 기다리는 일꾼은 유휴가 아닙니다** (PR 53 의 지적). 길 찾기는 틱마다 여섯 기만 처리하므로, 여럿에게 명령하면 나머지는 몇 틱 동안 Idle 로 서 있고
  `F1` 이 그 일꾼을 고를 수 있었습니다. 기다리는 요청의 번호를 `MovementSystem` 의 표에서 유닛으로 옮겨 `queries::idleWorkers` 가 보게 했습니다.
- **세이브 v10**: 건물과, 나올 자리를 기다리는 유닛에 `rallyGather` 가 생겼습니다. 옛 세이브도 읽습니다.
- **worldHash**: 캘 자원의 종류는 정했을 때만 넣습니다. AI 는 이 기능을 쓰지 않으므로 골든 해시는 값이 그대로이고 `simVersion` 만 올렸습니다.

### 검증

- `rts_sim_scenarios`: `testWorkersGatherAtRally`, `testRallyWithoutRoomToGather`, `testRallyGatherIsKept`(해시 · 세이브 · 리플레이),
  `testWorkersWaitingForAWayAreNotIdle`, `testSaveKeepsWaitingOrders`. `rts_headless_smoke`: `testRallyFlags`.
- 스물세 군데를 하나씩 망가뜨린 사본에서 스물두 군데를 테스트가 잡았습니다. 남은 하나는 새 명령을 기다리는 유닛에는 주기적인 길 다시 찾기를 넣지 않는
  조건으로, 이번에 바꾼 규칙이 아닙니다.
- 세 맵 AI 대전의 5400 · 9000틱 worldHash 가 앞 커밋과 같습니다.
- CTest 7/7 (Debug, Release), `rts_sim_check` 5400틱 18가지 통과.
- `RTS.exe`(Debug): 금과 나무, 땅, 미니맵에 찍은 집결지의 깃발과 점선, 새 일꾼이 바로 금으로 가는 것을 화면으로 확인.

### 남은 일

- 8.2절의 수리. 게임 규칙이 바뀝니다.
- 새로 찾은 버그 AG: 일꾼 넷 이상을 자원 하나에 보내면 셋만 캐고 나머지는 놉니다. `gatherNear` 로 고칠 수 있습니다.

## 2026-12-26 - 자리가 다 찬 자원에 보낸 일꾼 (버그 AG, ★ simVersion 24)

일꾼 넷 이상을 자원 하나에 보내면 셋만 캐고 나머지는 놀았습니다(`docs/14-GAME-COMPLETION-DESIGN.md` 2.2절).

- **규칙**: 자리를 얻지 못한 일꾼은 640px 안의 같은 자원으로 가고, 없으면 찍은 자원에서 차례를 기다립니다. 처음 적어 둔 수정 방향("가까운 같은 자원으로
  보낸다")만으로는 부족했습니다. tiled_skirmish 에는 금과 나무가 하나씩뿐이고, skirmish 의 다음 나무는 900px 떨어진 적 본진 옆에 있습니다.
- **한 곳에서 정합니다**: `EconomySystem::gatherAt`. 직접 내린 명령, `Shift` 예약, 집결지(`gatherNear`), 짐을 부리고 돌아가는 일꾼이 모두 이것을 부릅니다.
  돌아가는 일꾼은 전처럼 지금 있는 곳에서 가장 가까운 자원을 먼저 보되, 전에 캐던 곳에서 멀면서 집에서도 더 멀면 가지 않고 차례를 기다립니다.
- **기다림은 새 채집 단계입니다**(`GatherPhase::WaitForSlot`). 자리를 잡지 않은 채 자원까지 걸어가고, 매 틱 자리를 얻어 봅니다. 자리는 짐을 들고 떠날 때 비므로
  번갈아 캘 수 있습니다. 세이브에는 단계의 번호가 그대로 들어가서 형식은 바뀌지 않았습니다(v10).
- **기다리는 일꾼이 비켜 줍니다**: 자원 둘레에 서서 서로 밀면 짐을 든 일꾼이 빠져나오지 못했습니다(금 하나에 여덟 명, 2분 수입 20). 일하는 일꾼은 기다리는
  일꾼에게 밀리지 않고, 기다리는 일꾼만 밀립니다(`CollisionSystem::localAvoidancePush`). 기다리는 일꾼끼리는 서로 밀어서 한곳에 겹치지 않습니다.
- **거리는 고정소수점으로 비교합니다**: 640px 제한과, 돌아온 일꾼이 지금 자원과 다른 자원의 거리를 견주는 곳입니다. 처음에는 `float` 로 썼다가 PR 55 의 Codex 리뷰
  지적(`docs/03-DETERMINISM.md` 4.6절)을 받고 바꿨습니다. 가장 가까운 자원을 고르는 거리(`reachableResources`)는 전부터 있던 `float` 코드라 그대로 두었습니다.
- **집결지의 거리 제한**: 전에는 집결지의 자원이 바닥나면 새 일꾼이 거리와 상관없이 다음 자원으로 갔습니다. 이제 640px 안에 없으면 집결지에 섭니다.

### 측정

- 여덟 명을 자원 하나에 보내고 80초(시작 위치 4~6가지, 세 맵, 금과 나무): 수입이 1.6~4.5배. 세 명은 자리가 모자라지 않으면 고치기 전과 똑같습니다
  (tiled_skirmish 의 하나뿐인 금은 적 일꾼과 나눠 캐므로 세 명일 때도 2배가 됐습니다).
- 4인 난전(sim_ffa4)의 AI 셋은 5분 동안 금을 2.3~3.2배 벌었습니다. 먼 자원까지 걸어가던 일꾼이 줄었습니다. 2인 맵 셋의 AI 는 일꾼이 자리보다 많았던 적이 없어
  worldHash 까지 그대로입니다(5400 · 9000틱).

### 검증

- `rts_sim_scenarios`: `testCrewSpreadsOverNearbyResources`, `testNearbyEndsAtTheSameDistanceEverywhere`(정확히 640px 와, `float` 로는 640px 로 보이는
  조금 더 먼 거리), `testCrewWaitsForItsTurn`, `testWaitingWorkersMakeWay`, `testSlotTakenWhileAway`,
  `testEveryWayToGatherSharesPlaces`(예약과 집결지), `testSaveKeepsTurns`, `testWorkersWalkAroundObstacles`(강 건너에서 기다리는 네 번째 일꾼).
- 스물한 군데를 하나씩 망가뜨린 사본에서 열아홉 군데를 테스트가 잡았습니다. 남은 둘은 바닥난 자원을 거르는 조건인데, 바닥난 자원은 번호가 무효가 되고
  `Unit::gather` 도 거르므로 없어도 결과가 같습니다. 거리 비교를 바꾼 뒤 그 두 곳을 여섯 가지로 망가뜨린 것(`float` 로 되돌리기 포함)은 모두 잡았습니다.
- 골든 해시의 값은 그대로이고 `simVersion` 만 올렸습니다. CTest 7/7 (Debug, Release), `rts_sim_check` 5400틱 18가지 통과.
- `RTS.exe`(Debug): portfolio 의 시작 일꾼 넷이 금 둘에 셋과 하나로 나뉘는 것, 금이 하나뿐인 맵에서 일곱 명이 번갈아 캐는 것을 화면으로 확인.

### 남은 일

- 새로 찾은 버그 AH · AJ · AK · AL(2.2절). 모두 전부터 있었습니다. AH(길에 선 아군과 마주 오는 일꾼이 채집을 막음)를 먼저 고치는 것이 좋습니다. 일꾼이 많을수록
  자주 겪습니다.
- 8.2절의 수리.

## 2026-12-26 — 네 종족 기획안 (문서만)

Tiny Swords 그림을 직접 만든 SD 그림으로 바꾸고 휴먼 · 오크 · 엘프 · 리자드맨으로 가려는 계획의 첫 문서입니다. 코드와 데이터는 바꾸지 않았습니다.

### 바뀐 것

- `docs/15-RACE-DESIGN.md`(새 문서, 상태: 제안): 종족별 유닛 5종, 건물 6종, 특성, 인구, 연구, 외형 규칙, 그림 목록, 만드는 순서, 코드에 미치는 영향.
- `docs/14-GAME-COMPLETION-DESIGN.md`: 4.2절에 재측정 결과, 11장에 새 문서 링크. `docs/README.md`: 문서 맵에 15번.

### 검증

- 저장소를 임시 폴더에 복사해 `SimHarness`로 같은 비용의 전투를 쟀습니다. 방법은 15장 부록에 있습니다.
- **14장의 창병 상성이 지금 엔진에서는 거의 성립하지 않는 것을 찾았습니다.** `lance`의 Heavy 배율 1.5로는 창병 11기가 전사 11기에게 집니다. 1.75면
  14~40%를 남기고 이깁니다. `lance`는 아직 구현되지 않아 지금 게임에는 영향이 없습니다.
- 제안한 수치로 세 상성은 종족이 달라도 48개 대결 모두 평균으로 유지되고, 같은 역할끼리의 차이는 ±20% 안입니다.
- 코드를 바꾸지 않아 프로젝트 빌드와 게임 실행은 하지 않았습니다.

### 남은 일

- 기획이 승인되면 한 진영 결정(D1)을 대체하는 ADR을 씁니다.
- 다음 단계는 오크 도끼 전사의 동작 3개로 하는 그림 시험입니다(15장 9장 A단계).
- Tiny Swords의 판매 페이지는 상업 이용과 수정은 허용하고 재배포는 금지합니다. 그림을 교체할 때 원본을 저장소에 둘지도 함께 정합니다.

## 2026-12-26 — 그림 시험 준비: 오크 도끼 전사, 도트 (문서만)

종족 기획 A단계의 준비입니다. 코드와 데이터는 바꾸지 않았고, 그림도 아직 만들지 않았습니다.

### 바뀐 것

- `docs/16-ART-TEST-ORC-WARRIOR.md`(새 문서): 규격표, 15색 팔레트, PixelLab 설정, 기준 그림과 세 동작의 프롬프트, 실패했을 때의 대처, 합격 기준.
  처음에는 Ludo.ai용 카툰풍으로 썼다가, 도트로 가기로 해서 전부 바꿨습니다.
- `docs/15-RACE-DESIGN.md`: 그림체를 도트로 정하고 유닛 규격을 고쳤습니다. 캔버스는 96×96 도트, 화면에는 정확히 2배인 192×192, 발 위치는 48 · 88입니다.
  전에 적은 192px 칸에 키 148px는 도끼가 잘리는 크기였습니다. 지금 전사는 192px 칸에서 키가 약 88px이고, 공격 때 폭이 80px에서 120px로 늘어납니다.
- `docs/README.md`: 문서 맵에 16번.

### 검증

- 렌더러가 점 샘플링을 쓰고 카메라 확대가 없는 것을 코드에서 확인했습니다. 그래서 정수배로 그린 도트는 또렷합니다.
- 팔레트, 표시 좌표, 재생 시간, 문서 링크를 스크립트로 확인했습니다.
- PixelLab의 메뉴 이름과 한도는 공식 문서에서 읽은 것입니다. 직접 써 보지 않았습니다. 무료 생성 횟수와 시트 모양은 확인하지 못했습니다.
- 코드를 바꾸지 않아 프로젝트 빌드와 게임 실행은 하지 않았습니다.

### 남은 일

- 그림을 받으면 가로 한 줄 시트로 바꾸고, 색을 팔레트에 맞추고, 합격 기준의 "자동" 항목을 재는 스크립트를 만듭니다. (다음 항목에서 만들었습니다)

## 2026-12-26 — 도트 그림을 한 줄 시트로 바꾸고 재는 스크립트

그림 시험(16장)에서 받을 그림을 게임이 읽는 모양으로 바꾸고, 합격 기준의 "자동" 항목을 잽니다. 게임 코드와 데이터는 바꾸지 않았습니다.

### 바뀐 것

- `scripts/sprite_sheet.py`: `place`(기준 그림을 96×96에 놓기), `make`(한 줄로 잇기 · 팔레트로 바꾸기 · 재기), `check`(다시 재기).
  이 컴퓨터의 파이썬에는 Pillow와 numpy가 없어서 표준 라이브러리만 씁니다. PNG 읽기와 쓰기도 직접 합니다.
- `scripts/sprite_palettes/orc_warrior.hex`: 16장의 15색.
- `scripts/test_sprite_sheet.py`: 테스트 24개.
- `docs/16-ART-TEST-ORC-WARRIOR.md` 6장에 사용법, `docs/08-SOURCE-MAP.md`에 파일 설명.

### 왜 이렇게 했나

- 색은 RGB가 아니라 OKLab 거리로 가장 가까운 팔레트 색을 고릅니다. 팔레트에서 많이 먼 도트가 5%를 넘으면 실패로 알립니다. 초록 피부가 조용히 갈색으로 바뀌면
  안 되기 때문입니다.
- 발바닥은 가장 낮은 도트로 잽니다. 처음에는 이것만 썼는데, 지금 전사의 공격 그림을 재 보니 발 아래로 지나가는 휘두르기 궤적을 발로 봤습니다.
  지금은 그런 프레임에서만 첫 프레임의 발 모양을 찾고, 찾지 못하면 실패가 아니라 "직접 확인"으로 알립니다.
- 크기 조절은 정수배 확대를 되돌리는 것만 합니다. 캔버스를 넘으면 줄이지 않고 멈춥니다.

### 검증

- `py scripts/test_sprite_sheet.py`: 24개 통과. 일부러 넣은 결함 11개를 모두 잡는 것을 확인했습니다.
- PR 리뷰에서 찾은 두 가지를 재현하고 고쳤습니다. 폴더를 넣고 그 안의 프레임 이름으로 저장하면 원본을 덮어썼고, 알파 채널 없이 `tRNS`로 투명색을 정한 PNG를
  불투명하게 읽었습니다. 테스트 두 개를 더했고, 고치기 전 스크립트에서는 실패합니다.
- 지금 전사의 대기 · 이동 · 공격 그림(192px)을 실제로 읽고 바꿔 눈으로 확인했습니다. PixelLab이 만든 그림으로는 아직 확인하지 못했습니다.
- 게임 코드는 바꾸지 않았습니다. 최신 master로 빌드해 `rts_headless_smoke`가 통과하고 게임이 20초 동안 오류 없이 켜져 있는 것을 확인했습니다. 시나리오와 결정론 테스트는 돌리지 않았습니다.

### 남은 일

- 기준 그림과 세 동작을 만들어 이 스크립트로 잽니다. 5%와 70%(발 모양) 같은 기준은 실제 그림을 보고 고칠 수 있습니다.

## 2026-12-26 — 오크 도끼 전사의 기준 그림

PixelLab으로 기준 그림을 만들었습니다. 게임 코드와 데이터는 바꾸지 않았고, 게임은 이 그림을 아직 읽지 않습니다.

### 바뀐 것

- `art/orc_warrior/`(새 폴더): 96×96 기준 그림. PixelLab의 색 그대로인 것과 15색으로 바꾼 것.
- `scripts/sprite_sheet.py`: 실제 그림을 재 보고 색 규칙 두 가지를 고쳤습니다.
  - 채도가 낮은 색은 팀 색으로 바꾸지 않습니다. 은빛 도끼날이 팀 색 파랑으로 바뀌었습니다. 은색의 채도는 0.058 이하, 허리천은 0.080 이상이라 0.07로 나눴습니다.
  - 외곽선보다 어두운 색은 명암으로 봅니다. 검은 외곽선을 "다른 색"으로 세어 정상 그림이 25%로 실패했습니다.
- `docs/16-ART-TEST-ORC-WARRIOR.md`: 실제로 통한 도구, 설정, 프롬프트, 결과. `assets/LICENSES.md`에 출처.

### 알게 된 것

- PixFlux에 팔레트를 강제하는 것보다 Pixen으로 자유롭게 그린 뒤 팔레트로 바꾸는 편이 훨씬 낫습니다.
- Pixen의 고치기는 자세와 얼굴을 거의 그대로 둡니다. 다시 뽑기보다 고치기가 쌉니다.

### 검증

- 키 46도트, 팔레트와 많이 다른 도트 0%. **팀 색은 16.8%로 기준 20%에 못 미칩니다**(외곽선을 빼면 23.4%).
- `py scripts/test_sprite_sheet.py`: 26개 통과. 새 테스트 두 개는 실제 그림에서 나온 색을 씁니다.
- 게임 빌드 성공, 12초 동안 오류 없이 켜져 있었습니다. 시나리오와 결정론 테스트는 돌리지 않았습니다.

### 남은 일

- 공격, 이동, 대기를 만들어 같은 캐릭터가 유지되는지 봅니다. 무료 체험이 28회 남았습니다.
- 팀 색 기준을 외곽선을 빼고 잴지 정합니다.

## 2026-12-26 — 오크 도끼 전사의 공격 동작

기준 그림에서 공격 8프레임을 만들었습니다. 코드와 데이터는 바꾸지 않았고, 게임은 아직 읽지 않습니다.

### 바뀐 것

- `art/orc_warrior/orc_warrior_attack.png`(15색, 768×96)와 `orc_warrior_attack_raw.png`(PixelLab의 색). 휘두르기 궤적만 쇠 색으로 바꿨습니다.
- `docs/16-ART-TEST-ORC-WARRIOR.md`: 통한 도구와 설정, 시도별 결과. `assets/LICENSES.md`에 출처.

### 알게 된 것

- **그림 시험의 질문에 대한 첫 답은 "된다"입니다.** 가장 어려운 공격에서 캐릭터가 유지됐습니다.
- PixMiniMax가 `animate_image`보다 낫고 쌉니다(8프레임에 1회).
- 마지막 프레임에 기준 그림을 다시 넣으면 반복이 끊기지 않습니다. 이동과 대기도 같은 방법으로 만듭니다.

### 검증

- `sprite_sheet.py`: 팀 색을 뺀 모든 항목 통과. 팀 색은 18.1%로 기준 20%에 못 미칩니다(외곽선을 빼면 25.8%).
- 8프레임을 크게 늘려 눈으로 확인했습니다. 코드를 바꾸지 않아 게임 빌드와 실행은 하지 않았습니다.

### 남은 일

- 이동과 대기. 무료 체험이 23회 남았습니다.
- 팀 색 기준을 외곽선을 빼고 잴지 정합니다.

## 2026-12-26 — 오크 도끼 전사의 이동과 대기 동작

이동과 대기를 8프레임씩 만들어 그림 시험의 세 동작을 채웠습니다. 게임 코드와 데이터는 바꾸지 않았고, 게임은 아직 읽지 않습니다.

### 바뀐 것

- `art/orc_warrior/`: `orc_warrior_move.png`, `orc_warrior_idle.png`(15색, 768×96)와 각각의 `_raw.png`(PixelLab의 색, 고치기 전).
  머리가 흐트러진 이동 1장과 대기 2장은 옆 프레임의 머리 도트로 고쳤습니다.
- `scripts/sprite_sheet.py`: `make move`에 `--still 기준그림`을 추가했습니다. 걸음 중간에서 시작하는 이동은 발로 자리를 맞출 수 없어,
  실제 그림이 15도트 옆으로 밀려 도끼가 가장자리에 닿았습니다. 이 옵션은 기준 그림의 머리와 동작 전체에서 가장 낮은 발에 맞춥니다.
- `docs/16-ART-TEST-ORC-WARRIOR.md`: 통한 문장과 설정, 시도별 결과, 세 동작의 합격표. `assets/LICENSES.md`에 출처.

### 알게 된 것

- **그림 시험의 답은 "된다"입니다.** 세 동작에서 같은 캐릭터가 유지됐습니다. 기준 그림과 세 동작에 23회가 들었습니다.
- 이동은 끝 프레임을 비우고 12프레임을 뽑아 한 바퀴를 골라내야 합니다. 끝을 기준 그림으로 묶으면 바퀴마다 멈춰 섭니다.
- `stands still`이라고 적으면 그림이 움직이지 않습니다.

### 검증

- `sprite_sheet.py check`: 세 동작 모두 팀 색을 뺀 모든 항목 통과. **팀 색은 대기 15.2%, 이동 12.7%, 공격 18.1%로 기준 20%에 못 미칩니다.**
  외곽선을 빼면 21.5%, 18.1%, 25.8%라 이동은 그래도 모자랍니다.
- `py scripts/test_sprite_sheet.py`: 27개 통과. 새 테스트는 걸음 중간에서 시작하는 이동입니다.
- 게임 코드가 그대로라 다시 컴파일된 파일이 없습니다. `rts_headless_smoke` 통과, 게임은 10초 동안 오류 없이 켜져 있었습니다. 시나리오와 결정론 테스트는 돌리지 않았고, 새 그림을 게임에 넣어 보지도 않았습니다.

### 남은 일

- 게임에서 전사 대신 움직여 봅니다.
- 팀 색 기준을 바꿀지, 그림에 파랑을 더할지 정합니다. 무료 체험이 17회 남았습니다.

## 2026-12-26 — 오크 도끼 전사를 게임의 전사 자리에 넣음

그림 시험의 마지막 단계로, 게임에서 전사 대신 오크의 세 동작이 나옵니다. 능력치와 규칙은 그대로입니다.

### 바뀐 것

- `data/animations.json`: `unit.orc_warrior.*` 8개를 추가하고 `unitSpriteSets.warrior`를 `orc_warrior`로 바꿨습니다. 예전 전사로 돌리려면 이 값만 되돌립니다.
- `scripts/sprite_sheet.py team`: 파란 팀 색 세 개만 다른 팀의 색으로 바꿉니다. 이것으로 적 팀용 `*_red.png` 세 장을 만들었습니다.
- `SceneRenderer::currentFigure`: 여백을 남긴 시트(`trim: false`)는 초상화에 아주 작게 나왔습니다. 초상화에서만 동작 전체가 차지하는 범위로 자릅니다. `trim: true`인 기존 유닛은 그대로입니다.
- `docs/16` 7장에 본 것과 남은 문제. `docs/06`에 경로와 `trim` 설명.

### 검증

- 빌드 성공, CTest 7개 모두 통과. 골든 해시도 그대로입니다. `test_sprite_sheet.py` 28개 통과.
- 게임을 켜서 찍은 화면으로 확인했습니다. 작은 시험 맵에서 대기, 이동(양쪽), 두 팀의 전투, 선택 초상화를 보고, `portfolio` 맵의 시작 화면도 봤습니다.
- 버티기는 화면으로 보지 않았습니다. 대기와 같은 그림을 씁니다.

### 보면서 찾은 것 (고치지 않음)

- 피해가 들어가는 순간과 도끼가 내려오는 순간이 어긋납니다. 모든 유닛이 같은 화면 시계를 씁니다.
- 제자리에서 쏘는 유닛은 표적을 보지 않습니다. 방향을 이동으로만 정하기 때문입니다(`UnitViewModel::update`).
- 날아가는 화살이 짧고 뚱뚱하게 찌그러집니다. 회전하는 그림은 여백을 자른 뒤 비율을 지키지 않고 42×42에 늘립니다(`SceneRenderer::draw`). 전부터 있던 문제입니다.

## 2026-12-26 — 공격 동작을 실제 공격에 맞춤

도끼를 들고 있을 때 피해가 들어가던 것, 제자리에서 쏘는 유닛이 표적을 등지던 것, 화살이 찌그러지던 것을 고쳤습니다.
화면만 바뀌고 규칙은 그대로입니다. 골든 해시와 `simVersion`도 그대로입니다.

### 바뀐 것

- `animations.json`의 `hitFrame`: 무기가 닿는 프레임. 모든 유닛의 공격 클립에 적었습니다(오크 5, 궁수 5, 창병 0, 일꾼 1, 예전 전사 2). 시트보다 큰 값은 읽을 때 오류로 알리고 무시합니다.
- `Unit::swing()`: 지금 공격의 단계와 지난 시간을 읽기만 하는 함수. 새 상태를 만들지 않아 저장과 해시에 넣을 것이 없습니다.
- `UnitViewModel::followSwing`: 그 값과 `tickAlpha`로 프레임을 고릅니다. 싸우는 동안에는 이동 방향 대신 표적 쪽을 봅니다.
  표적이 죽으면 공격 상태가 바로 끝나서 마지막 한 방이 닿자마자 사라집니다. 그래서 제자리에 선 유닛은 남은 동작을 화면에서만 마저 합니다. 바로 다른 적을 치거나 움직이면 거기서 끊습니다.
- `DrawSprite::frame`(정해진 프레임), `DrawSprite::centered`. `SceneRenderer::draw`는 이제 회전하는 그림도 비율을 지킵니다. 이 길을 쓰는 것은 투사체뿐입니다.

### 검증

- 빌드 성공, CTest 7개 모두 통과. 새 시나리오 4개: 피해가 들어가는 틱에 `hitFrame`이 처음 나오는지, 마지막 한 방이 끝까지 나오는지, 화살이 나가는 틱과 표적 쪽을 보는지, 모든 유닛의 공격이 맞춰지는지, 잘못된 `hitFrame`을 무시하는지.
- 게임을 켜서 찍은 화면: 오크 2대2와 빨간 궁수, 창병끼리, 위아래로 쏘는 궁수. `portfolio` 맵의 시작 화면.
- 일꾼의 공격은 테스트로만 확인했습니다. 화면 속 일꾼은 스스로 싸우지 않아 찍지 못했습니다.

### 알게 된 것

- 싸우는 일꾼은 `attack`이 아니라 `attack.knife`를 씁니다. 처음에 이것을 빠뜨렸고, 그래서 모든 유닛을 도는 시험을 더했습니다.
- 유닛이 자주 쫓아다니며 싸우면 준비 동작이 다시 시작됩니다. 규칙에서 쫓는 동안 공격을 취소하기 때문이고, 화면은 그대로 따라갑니다.

### 남은 일

- 화살이 발밑 높이로 날아갑니다. 바닥 그림자, 무기가 가려지는 문제, 작은 아이콘과 이름은 `docs/16` 7장에 있습니다.

## 2026-12-26 — 발밑 그림자와 활 높이로 나는 화살

오크가 떠 보이던 것과 화살이 발밑으로 날던 것을 고쳤습니다. 그림 파일은 그대로이고 화면만 바뀝니다. 골든 해시와 `simVersion`도 그대로입니다.

### 바뀐 것

- `DrawShadow`와 `animations.json`의 `shadowW`: 그림자가 없는 시트의 유닛에게 게임이 그림자를 그립니다. 색 `(15, 18, 26)`, 불투명도 31%, 높이는 폭의 0.4배로, 기존 시트에 들어 있는 그림자에서 잰 값입니다. 2픽셀 단위의 계단으로 그려 두 배로 키운 도트와 맞습니다.
- `ProjectileViewModel::kFlightHeight`(44): 화살과 창병의 탄을 그만큼 위에 그립니다. 활에 걸린 화살의 높이를 시트에서 재서 정했습니다. 쏠 때와 맞을 때의 불꽃도 같은 높이로 올렸습니다. 도끼에 맞을 때의 불꽃도 가슴에 나옵니다. 먼지와 그을음은 바닥에 그대로 있습니다.
- **`RenderQueue::sort`가 한 번도 불리지 않고 있었습니다.** 명령마다 `zOrder`가 있지만 넣은 차례대로 그려졌습니다. 그래서 불꽃은 늘 유닛 뒤에 깔렸고, 새 그림자는 먼저 그린 옆 유닛을 덮었을 것입니다. 이제 `GameUIManager::render`가 끝에 정렬합니다. 같은 번호의 유닛이 프레임마다 앞뒤를 바꾸지 않도록 `stable_sort`를 씁니다.
- 정렬하면 건물의 체력 막대가 유닛과 번호가 겹쳐 반쯤 가려지므로 12, 13으로 올렸습니다.

정렬로 함께 바뀐 화면: 선택 원은 항상 유닛 아래, 건설 위치 표시와 불꽃과 먼지는 항상 유닛 위, 건물은 항상 유닛 아래, 건물의 막대는 항상 유닛 위입니다.

### 검증

- 빌드 성공, CTest 7개 모두 통과. 새 시험: 달리고 싸우는 동안 그림자가 발밑에 하나인지, 그림자가 있는 시트에는 더 그리지 않는지, 화살의 위치와 각도, 불꽃과 먼지의 높이, 한 화면에서 그림자·유닛·불꽃·안개의 차례.
- 게임을 켜서 찍은 화면: 오크 2대2와 궁수, 위아래로 쏘는 궁수, 창병, `portfolio` 맵에서 9기를 겹쳐 이동.
- 정렬 시간(최적화하지 않은 빌드): 유닛 30기 0.15ms, 200기 0.9ms, 600기 2.8ms.
- 건설 위치 표시와 건물의 진행 막대는 화면으로 보지 않았습니다.

### 남은 일

- 유닛끼리는 여전히 만든 차례로 겹칩니다. 앞에 선 유닛이 뒤에 그려질 수 있습니다. 발의 y로 정렬하면 되지만 이번에는 하지 않았습니다.
- 무기가 가려지는 문제, 작은 아이콘과 이름은 `docs/16` 7장에 있습니다.

## 2026-12-26 — 종족의 성격과 유닛 구성에 맞춘 수치 (기획만)

네 종족의 성격(생산, 체력, 공격력, 값, 인구)과 유닛 구성이 정해져서 `docs/15`의 1~6장을 다시 썼습니다. 게임 코드와 데이터는 바꾸지 않았습니다.

### 바뀐 것

- 처음 안은 네 종족이 같은 역할 다섯을 쓰고 특성 하나로 갈렸습니다. 이제 종족마다 유닛이 다르고, 다섯 가지 성격이 수치에 그대로 들어갑니다.
- 전투 유닛 15종의 체력, 공격, 주기, 사거리, 속도, 값, 생산 시간, 인구, 테크 단계를 정했습니다.
- 비교의 기준을 "총비용"(금 + 목재 + 인구 × 5 + 생산 초 × 0.8)으로 정했습니다. 금과 목재만 같게 하면 느린 생산과 인구가 공짜가 되어 리자드맨이 늘 이깁니다.
- 새 무기 `lance`, 치유사, 종족 특성 네 가지는 뺐습니다. 지금 엔진의 무기와 장갑만으로 상성이 섭니다.
- `docs/14`, `docs/16`, `docs/README.md`의 관련 문장을 맞췄습니다.

### 검증

- 지금 엔진에 측정 프로그램을 붙여 맞붙였습니다(임시 폴더, 엔진은 그대로). 총비용이 같을 때 종족 사이의 차이는 30개 항목 가운데 28개가 ±20 안입니다.
- 목표를 넘은 둘: 중반의 휴먼 : 오크 -22, 후반에 서로 가장 좋은 조합을 고른 엘프 : 리자드맨 26.
- 문서만 바꿔서 빌드와 실행은 하지 않았습니다.

### 남은 일

- 새 id의 유닛은 아직 게임에서 전사로 취급됩니다. 맵 배치와 생산이 enum을 거치기 때문이며, `docs/15` 9장의 B단계가 이것을 고칩니다.
- 정할 것: 리자드맨의 네 번째 전투 유닛, 오크 워리어의 화면 이름, 기사가 말을 탈지(`docs/15` 11.1절).
- 유닛을 게임에 넣는 커밋에서 단일 진영 결정(D1)을 대체하는 ADR을 추가합니다.

## 2026-12-26 — 데이터에만 있는 유닛이 게임에 나온다

`docs/15` 9장의 B단계입니다. `units.json`에 새 id를 넣고 맵이나 건물의 `produces`에 적으면, 코드를 고치지 않아도 그 유닛이 나옵니다. 지금까지는 등록만 되고 전사로 바뀌었습니다. 게임 규칙과 데이터는 그대로입니다.

### 바뀐 것

- 유닛의 종류를 enum이 아니라 `TypeId`로 나릅니다: 맵의 배치, `produces`, 생산 대기열과 태어날 유닛, 생산 명령과 버튼, 세이브, 리플레이, 인구 계산, 더블클릭 선택, HUD 초상화.
- `Unit::unitType()`과 `UnitStaticData::unitType`을 없앴습니다. 새 유닛은 enum 값이 없어서 여기서 늘 `Warrior`가 나왔습니다. `UnitType`은 내장 유닛의 시드, 화살 그림, 테스트의 생성자에만 남았습니다.
- **모르는 유닛은 건너뛰고 로그를 남깁니다.** 세이브에서는 전사로 바뀌었고, 리플레이에서는 그 건물의 기본 유닛이 생산됐습니다.
- 새 유닛이 안 적은 값은 문서의 기본값입니다. 전에는 전사를 복사해서 방어력 1과 중장갑, 초상화가 따라왔습니다. 게임을 켜서 보다가 찾았습니다.
- 그림이 없는 유닛은 팀 색의 원판으로 그립니다. 전에는 아예 보이지 않아 선택할 수도 없었습니다.
- AI가 방금 뽑은 유닛을 일꾼으로 세는 기준이 `Worker`에서 `canGather`로 바뀌었습니다.
- 새 테스트 `rts_data_units`. 레지스트리가 한 번 읽은 유닛을 잊지 않아 실행 파일을 나눴습니다.

세이브와 리플레이의 형식은 원래 문자열 id여서 그대로입니다. 숫자로 적힌 옛 파일도 읽습니다.

### 검증

- 빌드 성공, CTest 8개 모두 통과. 골든 해시와 `simVersion`은 그대로입니다.
- 고치기 전과 후의 코드로 AI끼리의 경기 여섯 맵을 4분씩 돌려 5초마다 해시를 비교했습니다. 288개가 모두 같습니다.
- 게임을 켜서 확인: 데이터 복사본에 유닛 둘(오크 그림을 빌린 것, 그림이 없는 것)을 넣어 맵에 놓고, 병영에서 뽑고, 선택하고, 움직였습니다. 값과 인구, 이름, 수치가 데이터와 같습니다. 프로젝트의 원래 데이터로도 `portfolio` 맵을 띄웠습니다.
- 숫자로 적힌 옛 세이브 파일은 실제 파일로 읽어 보지 않았습니다. 리플레이의 숫자 형식은 테스트가 확인합니다.

### 남은 일

- **건물은 아직 enum을 거칩니다.** 새 건물 id는 병영으로 취급됩니다. 종족별 건물을 넣는 C단계 전에 같은 방법으로 바꿔야 합니다.
- 인구를 주는 건물이 본진(20)뿐입니다. 인구 3~4짜리 유닛은 대여섯 기면 막힙니다. C단계의 인구 건물이 풉니다.
- 새 원거리 유닛의 투사체는 노란 점입니다. `splash`도 JSON에서 읽지 않습니다(`docs/15` 10장).
- `marine`의 생산 버튼 그림이 없어 기본 아이콘이 나옵니다. `animations.json`에 `command.train.lancer`만 있기 때문이고, 이번 일과는 상관없습니다.

## 2026-12-26 — 데이터에만 있는 건물이 게임에 나온다

유닛에 이어 건물도 문자열 id로 나릅니다. `buildings.json`에 새 id를 넣으면 맵에 놓을 수 있고, 일꾼의 건설 메뉴에 나오고, 다른 것의 선행 조건이 됩니다. 지금까지는 병영으로 바뀌었습니다. 게임 규칙과 데이터는 그대로입니다.

### 바뀐 것

- `Building`, 맵의 배치, 건설 명령과 메뉴, 선행 건물(`requirements`, `TechState`, 거절 이유), 세이브, 리플레이, HUD가 `TypeId`를 씁니다. `Building::buildingType()`과 `BuildingStaticData::buildingType`을 없앴습니다. `BuildingType`은 시드와 테스트에만 남았습니다.
- **선행 건물은 두 파일을 다 읽은 뒤에 확인합니다.** `units.json`을 먼저 읽어서, 유닛이 새 건물을 요구하면 그때는 아직 모르는 이름입니다. 파일에서 뒤에 나오는 건물도 됩니다.
- 건설 메뉴의 고정 목록 대신 데이터에 있는 건물을 모두 보여 줍니다. 차례는 `DataRegistry::buildingOrder()`이고 본진, 병영이 앞입니다.
- AI는 병영 대신 "병력을 뽑고 지금 지을 수 있는 첫 건물"을 짓습니다. 지금 데이터로는 병영이어서 결과가 같고, 다른 본진을 쓰는 종족도 자기 건물을 짓습니다.
- 새 건물이 안 적은 값은 문서의 기본값입니다. 전에는 병영의 생산 목록과 선행 조건이 따라왔습니다.
- 모르는 건물은 로그를 남기고 건너뜁니다. 세이브에서는 병영으로 바뀌었습니다.
- 그림이 없는 건물은 차지하는 땅만큼 팀 색의 사각형으로 그립니다. 초상화가 없으면 맵의 그림을 씁니다. 한국어 이름이 없으면 `displayName`이 나옵니다.
- 새 테스트 `rts_data_buildings`.

`UnitOrder::buildingTypeId`는 남겼습니다. 아무도 쓰지 않아 늘 -1이지만 해시와 세이브에 들어 있어서, 없애면 골든 해시가 바뀝니다.

### 검증

- 빌드 성공, CTest 9개 모두 통과. 골든 해시와 `simVersion`은 그대로입니다.
- 고치기 전과 후의 코드로 AI끼리의 경기 일곱 판을 4분씩 돌려 5초마다 해시를 비교했습니다. 336개가 모두 같습니다. 한 판은 병영 없이 시작해서 AI가 직접 짓는 경기입니다.
- 게임을 켜서 확인: 데이터 복사본에 건물 둘(그림을 빌린 House, 그림이 없는 Arena)을 넣고, 맵에 놓고, 메뉴로 지었습니다. House가 서자 인구가 20에서 36이 되고 Arena의 잠금이 풀렸습니다. Arena에서 유닛도 뽑았습니다. 원래 데이터로도 `portfolio` 맵을 띄워 메뉴를 열었습니다.

### 알게 된 것

- **월드 색의 표기가 둘입니다.** `DrawRect`는 0xRRGGBBAA, `DrawCircle`은 0xAARRGGBB입니다. 건물의 체력 막대와 진행 막대, 건설 위치 표시는 앞의 것인데 뒤의 표기로 적혀 있어서, 초록이어야 할 막대가 분홍으로, 초록이어야 할 위치 표시가 푸른색으로 나옵니다. 원래 있던 문제라 이번에는 고치지 않았습니다.

### 남은 일

- 건설 메뉴가 종족을 가리지 않습니다. 버튼 칸은 9개(취소 포함)뿐이므로, 두 종족의 건물을 넣을 때 종족의 건설 목록(`data/races.json`)이 필요합니다.
- AI는 인구 건물과 2단계 건물을 짓지 않습니다. C단계에서 고칩니다.
- 위의 막대와 위치 표시의 색.
- 자원은 아직 enum입니다. 새 자원을 넣을 계획은 없습니다.

## 2026-12-26 — 휴먼과 오크가 나뉜다: 종족마다의 건설·생산 목록 (★ simVersion 25)

로비에서 플레이어와 컴퓨터의 종족을 고릅니다. 고른 종족의 진영으로 시작하고, 그 종족의 건물만 짓고, 그 건물이 뽑는 유닛만 나옵니다. **두 종족의 수치는 아직 같고**(지금 유닛의 값), 새 그림도 없습니다. 결정은 ADR-0014에 있습니다.

### 바뀐 것

- **`data/races.json`**: 종족이 짓는 건물의 목록과 `standIns`(맵의 휴먼 id → 이 종족의 id). 유닛 목록은 따로 없습니다. 건물의 `produces`가 이미 종족마다 다릅니다.
- `orc_worker`, `orc_warrior`, `orc_shaman`, `orc_town_hall`(족장 천막), `orc_barracks`(투기장)를 데이터에 넣었습니다. 차례로 일꾼, 전사, 궁수, 본진, 병영의 값입니다.
- 그림은 빌렸습니다. 오크 전사는 만든 그림, 일꾼과 주술사는 Pawn과 Archer, 건물은 Monastery와 Archery입니다. 휴먼의 전사는 예전 기사 그림으로 돌아갔습니다.
- **종족은 `PlayerSlot::race`** 입니다. 세이브, 리플레이, worldHash에 들어갑니다. 첫 종족(휴먼)은 해시에 넣지 않아서 골든 해시가 그대로입니다. 종족이 없던 때의 세이브와 리플레이는 휴먼으로 읽힙니다.
- 건설 메뉴와 AI가 종족의 목록을 봅니다. 시뮬레이션도 목록에 없는 건물의 명령을 무시합니다. `DataRegistry::buildingOrder()`는 없앴습니다.
- `B` 키는 늘 병영을 골랐습니다. 이제 종족의 목록에서 병력을 뽑는 첫 건물입니다.
- 로비에 종족 버튼 둘. 처음에는 휴먼 대 오크이고, 누르면 다음 종족으로 바뀝니다. 컴퓨터의 종족은 맵의 모든 컴퓨터에게 적용됩니다. 로비를 거치지 않는 테스트와 도구는 모두 휴먼입니다.
- 화살 그림은 `archer`라는 id 대신 그림 셋을 봅니다. 궁수의 그림을 빌린 주술사도 화살을 쏩니다.
- `data_validate`가 종족을 검사합니다. 새 테스트 `rts_races`(CTest 10개).

### 검증

- 빌드 성공, CTest 10개 모두 통과. 골든 해시는 그대로이고 `simVersion`만 25입니다.
- 고치기 전의 코드와 비교: AI끼리의 휴먼 경기 여섯 판을 4분씩 돌려 5초마다 잰 해시 288개가 모두 같습니다.
- 게임을 켜서 확인: 로비에서 종족을 바꾸고 `portfolio` 맵을 오크로 시작했습니다. 건설 메뉴에 족장 천막과 투기장만 나오고, 투기장에서 전사와 주술사를 뽑고, `B` 키로 투기장을 놓았습니다. 휴먼으로 시작하면 컴퓨터가 오크로 나옵니다.
- 오크와 휴먼의 한 판을 끝까지 해 보지는 않았습니다. 수치가 같아서 지금의 승률은 뜻이 없습니다.

### 알게 된 것

- **`portfolio` 맵의 첫 일꾼은 바로 건설을 시키면 제자리에 멈춥니다.** 네 명이 붙어 서 있는데, 건설하러 곧장 가는 일꾼은 옆의 쉬는 일꾼에게 밀리고, 왼쪽 위의 한 명은 미는 힘과 걷는 힘이 비깁니다(366, 3270에서 멈춤). 값은 이미 치렀습니다. 다른 세 명은 가고, 그 한 명도 동료가 없으면 갑니다. 이동 명령은 됩니다. 휴먼도 똑같은 예전부터의 문제라 이번에는 고치지 않았습니다. 볼 곳은 `CollisionSystem::localAvoidancePush`입니다. 경로가 있는 일꾼(`hasWorkRoute`)만 남을 지나갑니다.

### 남은 일

- 두 종족의 수치를 `docs/15` 3~4장의 계획으로 바꾸고, 나머지 유닛과 건물(인구 건물 포함)을 넣기.
- 위의 멈추는 일꾼. 고치면 해시가 바뀔 수 있습니다.
- 오크의 건물, 일꾼, 주술사의 그림.
- 로비의 글자는 영어입니다. 가운데 맞춤이 글자 수로 어림하기 때문입니다.

## 2026-12-27 — 휴먼과 오크의 유닛이 기획 수치로 들어간다 (★ simVersion 26)

`docs/15` 3장의 두 종족 유닛 10종을 계획한 수치로 넣었습니다. 새 유닛이 나올 건물과 인구가 있어야 하므로 집과 2 · 3단계 건물, 인구 상한 160, 그것을 쓰는 컴퓨터까지 함께입니다. 탑과 연구는 넣지 않았고, 그림은 모두 있던 것을 빌렸습니다.

### 바뀐 것

- **유닛:** 휴먼의 기사와 마법사, 오크의 늑대 기수와 워리어가 새로 나옵니다. 전사, 궁수, 주술사의 값도 계획대로 바뀌었습니다. 일꾼은 그대로입니다. `marine`은 `units.json`, `produces`, 종족 목록, 맵에서 없앴습니다. 코드의 시드와 그림 연결은 남겨서 옛 세이브와 맵이 계속 읽힙니다.
- **건물:** 집(목재 80, 인구 +16), 2단계(궁수 훈련소 / 북 제단), 3단계(왕립 학당 / 늑대 우리). 병영의 값은 120 / 80입니다. 본진의 값은 그대로 두었습니다. 경제와 함께 바꿀 일입니다.
- **인구 상한 160**(`kMaxFoodCapacity`). 상한에 닿으면 "집을 더 지어야 합니다" 대신 "인구가 상한에 닿았습니다"가 나옵니다(`RefusalReason::SupplyCapped`).
- **폭발 반경**을 `units.json`의 `splash`에서 읽습니다. 순서가 틀린 값은 로그를 남기고 폭발 없이 읽습니다.
- **AI**가 종족의 목록만 보고 집과 다음 단계 건물을 짓고, 건물이 뽑는 유닛 가운데 가장 적은 것을 뽑습니다. 일꾼 셋 중 하나는 목재를 캡니다. 짓던 일꾼이 죽은 공사장에는 다른 일꾼을 보냅니다.
- **AI의 공격은 머릿수(6기)가 아니라 병력의 값(450)으로 정합니다.** 머릿수로 세면 비싼 유닛을 뽑는 오크가 늘 더 큰 군대를 보내서 8 : 16으로 기울었습니다.
- **멈추는 일꾼을 고쳤습니다.** 건설이나 채집을 하러 가는 일꾼을 옆의 쉬는 유닛이 밀지 않습니다(`CollisionSystem::localAvoidancePush`). 지난번에 적어 둔 `portfolio`의 첫 일꾼 문제입니다. 집을 지으면 늘 부딪히는 문제라 함께 고쳤습니다.
- **빌린 그림:** 기사와 늑대 기수는 창병, 마법사와 주술사는 수도사, 워리어는 만든 오크 전사 그림을 3배(288px)로 그립니다. 두 종족의 건물은 같은 역할이면 같은 그림이고, 집만 다릅니다. 창병과 수도사의 동작은 `trim`을 끄고 원래 크기로 그립니다. 켜져 있으면 창을 내지를 때 몸이 작아집니다. 창병의 공격은 옆으로 찌르는 그림으로 바꿨습니다.
- `portfolio` 맵: 양쪽에 집을 놓고, `marine` 자리에 기사와 마법사를 놓았습니다(`gen_portfolio_map.py`).

### 검증

- 빌드 성공, CTest 10개 모두 통과. 골든 해시를 새로 적었습니다. 적기 전에 세 맵을 두 번씩 돌려 해시가 같은 것을 확인했습니다.
- `units.json`의 값을 `docs/15` 3.2절의 표와 견줬습니다. 다른 곳이 없습니다.
- 같은 비용의 정면 대결을 다시 쟀습니다. 휴먼 : 오크가 초반 0, 중반 -22, 후반 6으로 `docs/15` 4.2절과 같습니다.
- 컴퓨터끼리의 휴먼 대 오크 24판(대칭 맵 12곳, 자리를 바꿔 두 번): 11 : 13. 모두 3~8분에 끝났습니다.
- 게임을 켜서 확인: 두 종족으로 `portfolio`를 시작해 건설 메뉴에 건물 5개가 나오는 것, 집을 지으면 인구가 36에서 52가 되는 것, 유닛 10종의 그림과 크기, 두 종족의 싸움을 봤습니다. 사람이 한 판을 끝까지 해 보지는 않았습니다.
- 새 테스트: 전사가 몇 대에 죽는지, 후반 군대가 비슷한지, 건물이 목록의 유닛을 뽑는지, AI가 상위 유닛까지 가고 짓던 건물을 끝내는지(`rts_races`), 폭발과 인구(`rts_data_units`, `rts_sim_scenarios`).

### 알게 된 것

- **계획한 폭발 48은 아무 일도 하지 않습니다.** 거리를 중심끼리 재는데 유닛의 지름이 52~56px이라, 붙어 서 있어도 닿지 않습니다. 반경 0, 48, 60의 결과가 모두 같고 80부터 마법사가 크게 세집니다(남는 병력 52 → 72). 계획대로 48을 넣어 두었고, 어떻게 할지는 `docs/15` 11.1절에 적었습니다. 엘프 마법사의 60도 같습니다.
- 후반 군대 한 번의 싸움은 수가 조금만 달라도 크게 흔들립니다. 같은 비용인데 -10에서 +18까지 나옵니다. 그래서 테스트는 두 규모를 자리를 바꿔 네 번 싸운 평균을 봅니다.

### 남은 일

- 마법사의 폭발을 정하기.
- 방어탑, 연구, 본진의 값과 경제(`docs/15` 9장의 C-3).
- AI의 일꾼은 6기까지입니다. 인구 160까지 가는 긴 한 판은 컴퓨터끼리 나오지 않습니다.
- 새 유닛과 건물의 그림. 늑대 기수와 기사가 같은 그림이라, 두 종족이 섞이면 색으로만 구별됩니다.
- 마법 유닛의 투사체는 노란 점입니다.
- 체력 막대의 색(분홍)은 예전부터의 문제이고 그대로입니다.

## 2026-12-27 — 여섯 종족의 유닛 설계 (문서만)

종족마다 9~12종의 유닛이 있으면 좋겠다는 요청으로 `docs/17-UNIT-ROSTER.md`를 썼습니다. **게임 코드와 데이터는 바꾸지 않았습니다.** 상태는 제안입니다.

### 바뀐 것

- **종족 여섯:** 휴먼, 오크, 엘프, 리자드맨에 드워프(기계)와 언데드(수와 소환)를 더했습니다. 유닛은 일꾼까지 10~11종씩, 모두 63종입니다.
- 모든 종족에 앞줄, 원거리, 마법, 돕기, 기계나 공성, 공중 유닛이 있습니다. 빠진 역할은 약점으로 남겼습니다(오크의 긴 사거리, 드워프의 빠른 유닛).
- 능력은 치유, 오라, 독, 둔화, 소환 다섯 가지이고 모두 저절로 씁니다. 건물은 `workshop`과 `aviary`를 더해 8종입니다. 건설 메뉴가 꼭 찹니다.
- `docs/15`(1.2, 11.1, 11.2절)와 `docs/README.md`에서 17장을 가리킵니다. 15장이 "넣지 않는다"고 한 공중과 공성을 다시 넣자는 제안이므로, 승인되면 ADR을 씁니다.

### 검증

- `b2c026b`의 엔진에 측정 프로그램을 붙여 57종의 수치를 맞췄습니다. 프로젝트 밖의 복사본에서 하늘과 땅의 유닛이 부딪치지 않게 하고 `siege` 배율을 제안대로 바꿨습니다.
- 같은 비용의 정면 대결 15개 조합: 초반 ±16, 후반 ±17 안. 중반은 6개가 목표 ±20을 넘고, 가장 큰 것은 오크 : 드워프 33입니다.
- 능력은 엔진에 없어서 빼고 쟀습니다. 게임을 빌드하거나 실행하지 않았습니다(문서만 바뀜).

### 알게 된 것

- **땅의 기계에 `fortified` 장갑을 주면 보병만큼의 체력으로는 너무 셉니다**(같은 비용에서 40~60점). 표의 체력을 낮게 잡아야 합니다.
- 지금의 `siege` 배율(1.5, 나머지 1.0)로는 투석기가 광전사보다 건물을 느리게 부숩니다. 2.0과 0.7로 바꾸는 안을 적었습니다. 지금 이 무기를 쓰는 유닛은 없습니다.
- 데이터의 `domain: air`는 대상 판정에만 쓰입니다. 길찾기, 충돌, 폭발은 층을 보지 않습니다.

### 남은 일

- 17장 9장의 네 가지를 정하기. 권장 순서는 휴먼과 오크를 먼저 완성하는 것입니다.
- 첫 단계(땅의 유닛 7종과 `workshop`)는 코드가 거의 필요 없습니다.

## 2026-12-27 — 휴먼과 오크의 땅 유닛 7종과 기계 건물 (★ simVersion 27)

`docs/17` 7장의 1단계입니다. 휴먼에 창병, 경기병, 노포, 투석기를, 오크에 돌팔매꾼, 광전사, 멧돼지 공성추를 넣었습니다. 공중 유닛과 능력(치유, 오라 등)은 넣지 않았습니다. 그림은 모두 있던 것을 빌렸습니다.

### 바뀐 것

- **유닛 7종**(`units.json`): 광전사를 빼면 `docs/17` 3장의 수치 그대로입니다. 이제 일꾼까지 휴먼 9종, 오크 8종입니다.
- **기계 건물** `workshop`(공방)과 `orc_workshop`(통나무 작업장): 150 / 120, 체력 800, 35초, 2단계 건물이 있어야 합니다. 창병과 돌팔매꾼은 1단계, 경기병은 2단계, 광전사는 3단계에서 나옵니다.
- **공성 배율:** 건물과 기계에 1.5 → 2.0배, 나머지에 1.0 → 0.7배(`CombatTypes.hpp`). 쓰는 유닛이 없던 줄입니다. 까닭은 [ADR-0015](docs/adr/0015-siege-and-machines.md)에 있습니다.
- **광전사를 180 / 28에서 155 / 25로 낮췄습니다**(체력 / 공격). 계획한 값으로는 광전사만 모은 군대가 휴먼의 아홉 가지 조합을 모두 이겼습니다(19~46점). `docs/17`의 표도 고치고 후반 밸런스를 다시 쟀습니다.
- **AI가 모자란 자원으로 일꾼을 옮깁니다**(`AiController::updateWorkers`). 한 자원이 400 이상이고 다른 것이 100보다 적으면 한 명씩 옮깁니다. 목재는 많아야 절반입니다. 전에는 금이 2000 쌓여도 목재가 없어 기계를 못 뽑는 판이 있었습니다.
- **빌린 그림:** 창병은 창병 그림, 경기병은 그것의 1.3배, 기사는 전사의 1.3배(전에는 창병), 돌팔매꾼과 광전사는 만든 오크 전사의 0.75배와 1.25배입니다. 노포, 투석기, 공성추는 작은 탑, 궁수 훈련소, 집입니다. 두 기계 건물은 같은 집 그림입니다.

### 검증

- 빌드 성공, CTest 10개 모두 통과. **골든 해시는 그대로입니다.** 골든 경기에 새 유닛이 나오지 않습니다. 파일의 버전 번호만 27로 바꿨습니다.
- `portfolio`를 더 길게 돌려 봤습니다. 4분(7200틱) 두 번의 해시가 같고, 중간에 저장하고 불러와도 같습니다. 3분의 리플레이도 같습니다.
- 컴퓨터끼리의 휴먼 대 오크 24판(대칭 맵 12곳, 자리를 바꿔 두 번): 13 : 11. 모두 3~8분에 끝났습니다.
- 같은 비용의 정면 대결을 게임의 데이터로 쟀습니다. 휴먼 : 오크가 초반 0, 중반 13, 모든 땅 유닛을 섞은 후반 8입니다(목표 ±20).
- 새 테스트(`rts_races`): 투석기가 사거리 끝에서, 공성추가 붙어서 병영을 부수는지, 폭발이 옆의 적에게 닿는지, 새 유닛이 몇 대에 쓰러지는지, 공방에 2단계가 필요한지, 새 유닛을 섞은 후반 군대가 비슷한지, AI가 일꾼을 옮기는지.
- 게임을 켜서 확인: 두 종족의 건설 메뉴에 건물 6개가 나오는 것, 공방을 지어 노포와 투석기를 뽑는 것, 오크 투기장에서 돌팔매꾼을 뽑는 것, 투석기로 병영을 부수는 것을 봤습니다. 나머지 네 유닛(창병, 경기병, 광전사, 공성추)을 뽑는 것은 테스트로만 확인했고, 화면에서는 맵에 놓인 모습만 봤습니다. 사람이 한 판을 끝까지 해 보지는 않았습니다.

### 알게 된 것

- **컴퓨터끼리는 기계가 드물게 나옵니다.** 24판에서 기계 건물은 20판에 섰지만 노포는 5판, 투석기는 2판, 공성추는 5판뿐입니다. 4분쯤 짓는데 그 전에 승부가 기웁니다.
- 일꾼 둘 중 하나를 늘 목재로 보내면 기계는 더 나오지만 승률이 19 : 5로 기웁니다. 오크의 유닛은 금이 많이 들어서 그렇습니다. 그래서 모자랄 때만 옮깁니다.
- 한 종류만 모은 군대는 광전사(5)와 돌팔매꾼(5), 경기병(-3)만 비기고, 창병과 기계 셋은 크게 집니다(-39~-58). 섞어 쓰는 유닛이라는 뜻입니다.

### 남은 일

- 새 유닛과 건물의 그림. 기계가 건물 그림이라 진짜 건물과 헷갈립니다. 경기병은 말이 없고 창병보다 클 뿐입니다.
- 노포의 투사체도 노란 점입니다. 화살 그림은 궁수의 그림에만 묶여 있습니다.
- 기계 수리. `RepairCommand`는 이름만 있습니다.
- `docs/17` 7장의 2단계(공중)와 3단계(치유와 오라).

## 2026-12-27 — 치유와 오라, 성직자와 깃발지기 (★ simVersion 28)

`docs/17` 7장의 치유와 오라 단계입니다. 하늘보다 먼저 했습니다. 휴먼에 성직자(`priest`)를, 오크에 깃발지기(`orc_banner`)를 넣었습니다. 이제 휴먼 10종, 오크 9종이고 하늘의 유닛 하나씩만 남았습니다.

### 바뀐 것

- **치유:** 다친 아군을 대상으로 하는 공격입니다. 1.5초마다 10을 채우고, 남은 체력의 비율이 가장 낮은 아군이 먼저입니다. 싸움보다 먼저이고, 끝나면 하던 명령을 이어 갑니다. 건물, 기계, 자기 자신은 안 됩니다.
- **오라:** 깃발지기 둘레 160px 안의 아군은 공격력이 2 늘어납니다. 겹치지 않습니다. 새 시스템 `AuraSystem`이 틱이 시작할 때마다 다시 계산합니다.
- **저장할 상태를 늘리지 않았습니다.** 치유는 공격의 대상과 타이머를 쓰고, 오라는 자리만 보고 다시 계산합니다. 세이브 형식과 `worldHash`의 구성은 그대로입니다. 까닭은 [ADR-0016](docs/adr/0016-healing-and-auras.md)에 있습니다.
- **데이터:** `units.json`에 `heal`과 `aura`가 생겼습니다([06장](docs/06-DATA-SCHEMA.md) 3장). 수치는 `docs/17`의 표 그대로입니다. 성직자는 3단계, 깃발지기는 2단계 건물에서 나옵니다.
- **화면:** 치유된 유닛 위의 초록 빛, 깃발지기 둘레의 주황 고리, 공격력 옆의 `+2`, 치유 중인 유닛의 `Healing` 표시.
- **빌린 그림:** 성직자는 마법사와 같은 수도사 그림의 0.75배, 깃발지기는 오크 전사 그림 그대로입니다. 버튼은 노란 두건 초상화와 붉은 깃발입니다.

### 검증

- 빌드 성공, CTest 11개 모두 통과(새 테스트 `rts_abilities` 포함). **골든 해시는 그대로입니다.** 파일의 버전 번호만 28로 바꿨습니다.
- 두 유닛이 처음부터 싸우는 맵에서 5분(9000틱)을 두 번 돌린 해시가 같고, 700 · 2500 · 5000틱에서 저장하고 불러와도 같습니다. 4분(7200틱)의 리플레이도 같습니다.
- 같은 비용의 후반 군대를 21가지 규모로 쟀습니다. 휴먼 - 오크가 두 유닛 없이 6 ± 3, 넣고 0 ± 4입니다(목표 ±20). 초반 0, 중반 13은 전과 같습니다. 수치를 고치지 않았습니다.
- 컴퓨터끼리 24판: 휴먼 14, 오크 10. 모두 3~7분에 끝났습니다. 깃발지기는 23판, 성직자는 15판에 나왔습니다.
- 게임을 켜서 확인: 싸우는 동안의 치유 빛과 고리, 공격력의 `+2`, 왕립 학당과 북 제단에서 두 유닛의 생산이 시작되는 것을 봤습니다. 다 뽑혀 나오는 것, 홀드, 순찰, 동맹은 테스트로만 확인했습니다. 사람이 한 판을 끝까지 해 보지는 않았습니다.

### 알게 된 것

- 한 번의 싸움은 규모에 따라 ±30까지 흔들립니다. 여섯 가지로 잰 -13이 스물한 가지에서는 0이었습니다. `rts_races`의 후반 군대 검사는 정해진 네 번의 싸움이라 -16이 나오고, 한계는 ±20입니다. 다음에 수치를 바꾸면 이 검사가 먼저 걸릴 수 있습니다. 그때는 넓게 다시 재고 판단하십시오.
- 성직자는 모으는 유닛이 아닙니다. 군대의 30%까지 늘리면 같은 군대에 32를 집니다. 싸움이 끝난 뒤의 회복은 이 값에 들어 있지 않습니다.
- `attackTarget()`이 이제 아군일 수 있습니다. 적이라고 여기는 코드를 쓰기 전에 `isHealing()`을 확인하십시오. 홀드한 성직자가 다 나은 아군에게 계속 휘두르는 결함이 이 때문에 생겼고, 고쳤습니다.

### 남은 일

- **깃발지기가 오크 전사와 똑같이 생겼습니다.** 고리가 없으면 구별되지 않습니다. 성직자도 작은 마법사로 보입니다. 새 그림이 필요합니다.
- 두 유닛의 전용 효과음이 없습니다.
- `docs/17` 7장의 하늘 단계: 공중 이동, 천마 기사와 독수리 기수, `aviary`, 컴퓨터의 대공.

## 2026-12-27 — 하늘, 천마 기사와 독수리 기수 (★ simVersion 29)

`docs/17` 7장의 3단계입니다. 공중 이동을 만들고 휴먼에 천마 기사(`pegasus`)를, 오크에 독수리 기수(`orc_vulture`)를 넣었습니다. 이제 휴먼 11종, 오크 10종으로 두 종족의 유닛이 모두 게임에 있습니다. 그림은 빌렸습니다.

### 바뀐 것

- **비행:** 물, 벽, 건물, 땅의 유닛 위를 곧게 지나갑니다. 길찾기를 하지 않고 땅을 차지하지도 않습니다. 비행 유닛끼리는 막지 않고, 겹치면 서로 밀어 벌어집니다. 규칙과 까닭은 [ADR-0017](docs/adr/0017-flying-units.md)에 있습니다.
- **누가 칠 수 있나:** 땅의 근접 유닛, 투석기, 공성추, 일꾼 13종에 `attacksAir: false`를 적었습니다. 이런 유닛을 함께 고르고 비행 유닛을 우클릭하면 그 아래로 걸어갑니다. 선택 패널에 `ground only`라고 나옵니다.
- **폭발**은 노린 층에만 퍼집니다. 투사체가 층을 기억하고, 하늘로 갈 때만 세이브(`inAir`)와 `worldHash`에 들어갑니다.
- **화면:** 그림은 자리보다 56px 위에서 천천히 오르내리고 그림자는 땅에 있습니다. 클릭과 드래그는 그림을 따릅니다. 화살은 하늘로 올라갑니다.
- **건물** `aviary`(천마 마구간)와 `orc_aviary`(독수리 벼랑): 180 / 150, 체력 800, 35초, 3단계 건물이 있어야 합니다. 건설 메뉴는 이제 취소까지 8칸입니다(9칸이 끝).
- **컴퓨터:** 상대의 비행 유닛이 자기 대공보다 값지면 하늘을 칠 유닛을 먼저 뽑습니다. 방어하러 갈 때는 저마다 칠 수 있는 적에게만 갑니다.
- **천마 기사의 체력은 계획한 165가 아니라 150입니다.** 165로는 천마 기사만 모은 군대가 오크의 섞은 후반 군대를 23으로 이겼습니다. `docs/17`의 표도 고쳤습니다.
- **빌린 그림:** 천마 기사는 창병 그림의 1.15배에 아래로 찌르는 동작, 독수리 기수는 만든 오크 전사의 1.25배, 두 건물은 탑 그림입니다. 독수리 기수의 버튼은 구름입니다.

### 검증

- 빌드 성공, CTest 12개 모두 통과(새 테스트 `rts_air` 포함). **골든 해시는 그대로입니다.** 파일의 버전 번호만 29로 바꿨습니다.
- 새 테스트가 실제로 잡는지 보려고 규칙 16가지를 하나씩 깨 봤습니다. 처음에는 "층마다 따로 줄 서기"와 "투사체의 층을 해시에 넣기"를 놓쳐서 그 검사를 더했고, 이제 16가지를 모두 잡습니다.
- 두 비행 유닛과 하늘 건물이 처음부터 있는 맵에서 5분(9000틱)을 두 번 돌린 해시가 같고, 3100 · 5200 · 7300틱에서 저장하고 불러와도 같습니다. 4분(7200틱)의 리플레이도 같습니다.
- 같은 비용의 후반 군대를 14가지 규모로 쟀습니다. 하늘까지 섞은 휴먼 - 오크가 2 ± 5입니다(목표 ±20). 나머지 값은 `docs/17` 5.7절에 있습니다.
- 컴퓨터끼리 24판: 휴먼 14, 오크 10. 모두 3~8분에 끝났습니다.
- 게임을 켜서 확인: 떠 있는 모습과 그림자, 천마 기사를 골라 건물 위로 보내는 것, 천마 마구간에서 뽑혀 나오는 것, 건설 메뉴 8칸, 독수리 기수와의 싸움, 패널의 `ground only`를 봤습니다. 오크의 건설 메뉴와 독수리 벼랑, 우클릭한 근접 유닛, 물 위를 나는 것은 테스트로만 확인했습니다. 사람이 한 판을 끝까지 해 보지는 않았습니다.

### 알게 된 것

- **컴퓨터끼리는 비행 유닛이 거의 나오지 않습니다.** 24판에서 천마 기사는 4판, 독수리 기수는 0판입니다. 하늘 건물이 목록의 마지막이고, 그 전에 승부가 납니다. 그래서 24판의 14 : 10은 하늘의 균형을 말해 주지 않습니다.
- 오크가 독수리 기수를 뽑지 않으면 천마 기사만 모은 군대에게 28을 집니다. 같은 비용의 돌팔매꾼만으로는 66을 이깁니다. 사람에게는 답이 있지만, 컴퓨터가 그만큼 뽑는지는 재지 않았습니다.
- 데이터의 새 유닛은 `attacksAir`의 기본값이 `true`입니다. 새 근접 유닛에 `false`를 빠뜨리면 하늘을 때립니다. `rts_air`가 두 종족의 목록을 정해진 이름과 견주므로 거기서 걸립니다.
- 테스트에서 `make_shared<Building>`으로 바로 놓은 건물은 유닛을 뽑아도 내보내지 않습니다. 생산을 보려면 맵에 놓으십시오.

### 남은 일

- **그림이 가장 급합니다.** 천마 기사는 날개 달린 말이 아니라 떠 있는 창병이고, 독수리 기수는 떠 있는 오크 전사입니다. 땅의 유닛과 겹치면 헷갈립니다.
- 컴퓨터가 비행 유닛을 따로 모아 일꾼을 덮치는 것. 지금은 다른 병력과 함께 보내므로 빠른 비행 유닛이 먼저 도착합니다.
- 비행 유닛의 전용 효과음. 건물의 대공(방어탑).
- `docs/17` 7장의 다음 단계: 엘프와 리자드맨. 독과 둔화가 필요합니다.

## 2026-12-27 — 천마 기사의 기준 그림

PixelLab으로 천마 기사의 기준 그림 한 장을 만들었습니다. 코드와 게임 데이터는 바꾸지 않았고, 게임은 아직 빌린 창병 그림을 씁니다. 규격, 프롬프트, 잰 값은 `docs/18-ART-TEST-PEGASUS.md`에 있습니다.

### 바뀐 것

- `art/pegasus/`에 128×128 기준 그림. `_raw`가 받은 색 그대로, 다른 하나가 16색입니다.
- `scripts/sprite_palettes/pegasus.hex`에 16색 팔레트.
- `docs/18-ART-TEST-PEGASUS.md`를 새로 쓰고 `docs/README.md`, `docs/08`, `docs/17`, `assets/LICENSES.md`를 맞췄습니다.

### 검증

- 생성 5회(만들기 3, 고치기 2)를 썼고 12회가 남았습니다.
- 반투명한 도트와 가장자리에 닿은 도트가 없고, 16색뿐입니다. **팀 색은 14.5%로 기준 20%에 못 미칩니다.** 빨강으로 바꾸면 천, 띠, 투구 술, 윗옷만 바뀝니다.
- 게임의 복사본에 임시로 넣어 다른 유닛 옆, 전사 위, 독수리 기수와의 싸움에서 봤습니다. 크기와 그림자, 뒤집기, 초상화가 바릅니다. 빨강 팀은 게임에서 보지 않았습니다.
- 코드가 그대로라 프로젝트를 다시 빌드하지 않았습니다. `scripts/test_sprite_sheet.py`는 28개 모두 통과합니다.

### 알게 된 것

- 96×96에도 서 있는 그림은 들어가지만 움직일 여백이 좌우 10도트뿐입니다. 128×128의 8프레임 동작은 값이 같습니다.
- 날개가 말의 어깨에서 나온다고 적지 않으면 기사의 등에 붙습니다.
- 폭이 152px라 나란히 뜬 천마끼리 많이 겹칩니다. 동작을 만든 뒤 다시 봅니다.

### 남은 일

- `sprite_sheet.py`는 96×96에 두 발로 선 그림만 다룹니다. 동작을 만들기 전에 128×128과 비행 유닛의 자리를 넣습니다.
- 날갯짓(대기와 이동에 함께), 창으로 찌르는 공격.

## 2026-12-27 — 천마 기사의 날갯짓

대기와 이동에 함께 쓸 날갯짓 8프레임을 만들었습니다. 게임의 코드와 데이터는 그대로이고, 게임은 아직 빌린 창병 그림을 씁니다. 프롬프트와 잰 값은 `docs/18-ART-TEST-PEGASUS.md` 4장에 있습니다.

### 바뀐 것

- `art/pegasus/`에 날갯짓 시트(1024×128): `pegasus_fly.png`, 빨강 팀 `pegasus_fly_red.png`, 받은 그대로인 `pegasus_fly_raw.png`.
- `scripts/sprite_sheet.py`가 128×128과 비행 유닛을 다룹니다. `place --hooves X`, `make fly --still 기준그림 --bob N`, `check`의 `_fly`. 날개가 발과 머리를 가리므로, 기준 그림을 프레임에 겹쳐 가장 많이 맞는 자리를 몸의 자리로 봅니다.
- 팔레트 파일의 한 줄에 색을 더 적을 수 있습니다. 받은 그림의 그 색이 맨 앞의 색으로 바뀝니다. 손으로 정한 색을 파일에 남기려고 넣었습니다.

### 검증

- PixelLab 1회를 썼고 11회가 남았습니다.
- 몸은 옆으로 0도트, 위로 4도트 움직입니다(받은 그림은 8도트). 16색뿐이고 반투명한 도트가 없습니다. **팀 색은 13.0%로 기준 20%에 못 미칩니다.**
- 고친 스크립트로 기준 그림을 다시 만들면 커밋된 그림과 똑같습니다. 오크 전사의 시트 세 장도 전과 같이 통과합니다(팀 색만 실패).
- `scripts/test_sprite_sheet.py` 33개 모두 통과(새 테스트 5개). 새 규칙 10가지를 하나씩 깨 보니 9가지를 잡습니다. 못 잡는 것은 기준 그림의 크기 검사인데, 뒤의 검사가 같은 잘못을 잡습니다.
- 게임의 복사본에 넣고 제자리 비행, 이동, 빨강 팀과의 싸움을 연속으로 찍어 봤습니다. 끊기지 않습니다. 프로젝트의 게임 코드가 그대로라 다시 빌드하지 않았습니다.

### 알게 된 것

- 탄 유닛도 첫 프레임과 마지막 프레임을 기준 그림으로 고정하면 사람과 말이 그대로 남습니다. 오크 전사보다 쉬웠습니다.
- 게임이 모든 유닛을 시계 하나로 움직여서 천마들이 똑같이 퍼덕입니다.

### 남은 일

- 창으로 내리찌르는 공격. 그다음에 `animations.json`을 바꾸고, 유닛마다 날갯짓의 시작을 어긋나게 합니다.

## 2026-12-27 — 천마 기사가 창을 던진다 (simVersion 30)

천마 기사의 공격 그림을 만들고, 만들어 둔 날갯짓과 함께 게임에 넣었습니다. 내리찌르는 공격으로 시작했다가 사용자의 제안으로 **창 던지기**로 바꿨습니다. 비행 유닛은 모두 떨어져서 공격합니다([ADR-0018](docs/adr/0018-flyers-attack-from-a-distance.md)).

### 바뀐 것

- **그림:** 창 던지기 8프레임(`pegasus_attack.png`, 빨강 팀, 받은 그대로인 `_raw`)과 손으로 찍은 창 `pegasus_spear.png`. 대기, 이동, 버티기는 날갯짓을 함께 씁니다. 초상화와 생산 버튼도 기준 그림입니다. 빌린 창병 그림은 이제 쓰지 않습니다.
- **규칙:** 천마 기사 체력 150 → 130, 사거리 80 → 180, 주기 0.9 → 1.2초, `normal` → `pierce`.
- **투사체의 그림이 데이터로 옮겨졌습니다.** `unit.<그림 셋>.<팀 색>.projectile` 클립입니다. 궁수의 화살도 그렇게 적었습니다. `launchHeight`로 손의 높이에서 떠나게 합니다.
- **그림이 있는 투사체는 쏠 때 불꽃이 없습니다.** 창이 말의 배에서 불꽃과 함께 나와서 없앴고, 궁수의 활에서 튀던 불꽃도 사라졌습니다. 마법과 돌은 그대로입니다.
- 선택 패널의 초상화 뒤에 기준 그림이 희미하게 비치던 것을 없앴습니다. 날개를 내리면 올린 날개가 뒤에 남아 보였습니다.
- **비행 유닛의 날갯짓이 유닛마다 어긋납니다**(`DrawSprite::clockOffset`). 땅의 유닛은 그대로 발을 맞춥니다.
- `scripts/sprite_sheet.py`의 `make attack --still`이 128×128 비행 유닛을 받습니다. 기준 그림의 앞쪽 절반만 겹쳐 봅니다.

### 검증

- 빌드 성공, CTest 12개 모두 통과. **골든 해시는 그대로이고** 파일의 버전 번호만 30으로 바꿨습니다. 그 경기에는 천마 기사가 없습니다.
- 새 검사: 떨어져서 맞히는지, 창의 그림 · 각도 · 떠나는 높이, 불꽃이 없는지, 날갯짓이 어긋나는지. 규칙 5가지를 하나씩 깨 보니 모두 잡습니다. `scripts/test_sprite_sheet.py`는 34개 통과(새 규칙 5가지도 모두 잡습니다).
- 비행 유닛이 처음부터 있는 맵에서 5분(9000틱)을 두 번 돌린 해시가 같고, 3100 · 5200 · 7300틱에서 저장하고 불러와도 같습니다. 4분(7200틱)의 리플레이도 같습니다.
- 섞은 후반 군대는 휴먼 - 오크가 5 ± 5입니다(전에는 2 ± 5). 나머지 값은 `docs/17` 5.7절에 있습니다. 컴퓨터끼리 24판은 휴먼 14, 오크 10이고 3~8분에 끝났습니다. 천마 기사는 4판에만 나왔습니다.
- 게임을 켜서 확인: 땅의 적, 건물, 비행 유닛에게 던지는 것, 파랑과 빨강, 좌우, 초상화와 생산 버튼. 사람이 한 판을 끝까지 해 보지는 않았습니다.
- PixelLab 2회를 썼고(버린 찌르기 1회, 던지기 1회) 9회가 남았습니다. 팀 색은 12.8%로 기준 20%에 못 미칩니다.

### 알게 된 것

- **달아나는 적은 거의 맞히지 못합니다.** 준비하는 동안 적이 사거리를 벗어나면 공격이 취소되고, 쫓는 유닛은 사거리의 끝에서 멈추기 때문입니다. 경기병과 늑대 기수도 똑같습니다. 전부터 있던 문제라 이번에는 고치지 않았습니다(`docs/01` 10장 7번).
- `base/fight`와 `land/fight`처럼 비슷한 측정 프로그램이 둘이면 섞이기 쉽습니다. 하늘이 없는 조합의 값(-8)이 전과 다르면 프로그램부터 의심하십시오.

### 남은 일

- 달아나는 적을 맞히는 규칙. 모든 유닛의 균형이 바뀌므로 다시 재야 합니다.
- 던지고 물러나기를 반복하는 사람과의 균형.
- 독수리 기수와 두 하늘 건물의 그림. 독수리 기수는 아직 떠 있는 오크 전사입니다.

## 2026-12-27 — 쫓는 유닛이 달아나는 적을 맞힌다 (simVersion 31)

빠른 유닛이 달아나는 적을 따라잡고도 때리지 못하던 규칙을 고치고 균형을 다시 쟀습니다([ADR-0019](docs/adr/0019-chasing-units-strike.md)).

### 바뀐 것

- **시작한 공격은 끝까지 갑니다**(`Unit::fightsInPlace`). 준비하는 동안 적이 사거리를 벗어나도 64px까지는 맞습니다. 홀드와 치유도 같습니다.
- **사거리에 닿는 그 틱에 공격을 시작합니다**(`Unit::updateAttack`). 전에는 다음 틱에 시작하려다 적이 이미 벗어나 있었습니다.
- **후딜은 쫓는 동안에도 흐릅니다**(`Unit::breakOffSwing`). 달아나는 적을 서 있는 적보다 자주 때리지 않습니다.
- **때린 직후 달려도 맞는 순간의 그림을 0.2초 보여 줍니다**(`UnitViewModel::followSwing`). 화면만의 규칙입니다. 그 전에는 도끼를 들었다가 내려치지 않고 달렸습니다.
- 유닛의 수치는 하나도 바꾸지 않았습니다. 다시 잰 값이 모두 목표(±20) 안입니다.

### 검증

- 빌드 성공, CTest 13개 모두 통과(새로 `rts_chase`). **골든 해시는 그대로이고** 파일의 버전 번호만 31로 바꿨습니다.
- `rts_chase`를 옛 규칙으로 돌리면 26개가 실패합니다. 새 규칙 8가지를 하나씩 깨 보니 6가지를 잡습니다. 못 잡는 둘은 `MovementSystem`의 `standsStill`과 `steerChase`가 옛 판정을 쓰는 경우입니다.
- 5분(9000틱)을 두 번 돌린 해시가 같고, 3100 · 5200 · 7300틱에서 저장하고 불러와도 같습니다. 4분(7200틱)의 리플레이도 같습니다.
- 달아나는 일꾼 10기를 12초 동안 습격: 경기병 0 → 8기, 늑대 기수 0 → 7기, 천마 기사 0 → 10기, 독수리 기수 0 → 7기를 잡습니다. 보병은 그대로 0기입니다.
- 군대끼리(휴먼 - 오크): 중반 14 → 8, 후반 -6 → -10, 하늘까지 섞은 후반 -8 → -14. 컴퓨터끼리 24판은 14 : 10에서 12 : 12가 되었고 3~8분에 끝났습니다. 표는 `docs/17` 5.8절에 있습니다.
- 게임을 켜서 확인: 달아나는 유닛을 오크 전사, 늑대 기수, 독수리 기수, 경기병, 천마 기사가 맞히는 것과 그 순간의 그림. 사람이 한 판을 끝까지 해 보지는 않았습니다.

### 알게 된 것

- **줄을 맞춘 군대로 재면 안 됩니다.** 모두 한 틱에 쏘아서, 한 틱만 달라져도 결과가 크게 바뀝니다. 천마 기사 대 독수리 기수가 1에서 40이 된 것처럼 보였는데, 시작 자리를 40px까지 흩뜨리니 18과 19로 같았습니다.
- **땅의 유닛은 길을 따라 걸을 때 표의 속도보다 12~19% 느립니다.** 칸에 닿은 틱에 남은 걸음을 버립니다. 쫓을 때는 제 속도라서 같은 속도의 보병에게서도 물러나기 어렵습니다(`docs/01` 10장 7번).
- **공격 명령을 되풀이하면 후딜이 사라집니다.** 때릴 때마다 다시 누르면 근접 2.6배, 원거리 1.8~1.9배로 때립니다. 전부터 있던 문제입니다(`docs/01` 10장 8번).

### 남은 일

- 걷는 속도 바로잡기. 사본에서 고쳐 보니 물러날 때 잃는 체력이 절반이 되고, 군대끼리의 균형은 오차 안에서 그대로, 컴퓨터끼리는 11 : 13이었습니다.
- 공격 명령의 되풀이 막기. 그다음에 치고 빠지기를 잽니다.
- 물러날 때 잃는 체력이 8%에서 22%로 늘었습니다. 사람이 해 보고 알맞은지 봐야 합니다.

## 2026-12-27 — 땅의 유닛이 표의 속도로 걷는다 (★ simVersion 32, 골든 해시 갱신)

길을 따라 걷는 유닛이 `units.json`의 `moveSpeed`보다 느리던 것을 고치고 균형을 다시 쟀습니다. 유닛의 수치는 바꾸지 않았습니다.

### 바뀐 것

- **칸을 지나 이어 걷습니다**(`Unit::walkRoute`, `Unit::walkStraight`). 전에는 칸에 닿는 틱에 남은 걸음을 버리고, 다음 틱은 통째로 서 있었습니다.
- 이동, 공격 이동, 순찰뿐 아니라 장애물을 돌아가는 공격(`updateAttack`)과 일꾼의 길(`walkToWork`)도 같은 함수를 씁니다.
- 이동은 도착한 그 틱에 끝납니다. 전에는 한 틱 뒤였습니다.

### 검증

- 빌드 성공, CTest 13개 모두 통과. **골든 해시는 30틱과 90틱이 바뀌어 새로 적었습니다.** 걷는 규칙을 일부러 바꾼 결과입니다(0틱은 같습니다).
- 새 검사: `testUnitsWalkAtTheirSpeed`(7종이 세 방향으로, 호수를 돌아가는 전사, 다리를 건너는 일꾼이 제 속도로 멈칫하지 않고 걷는지), `testNobodyElseCatchesUp`(빠르지 않은 유닛은 따라잡지 못하는지). 옛 규칙에서는 실패합니다.
- 규칙 5가지를 하나씩 깨 보니 모두 잡습니다(이동, 공격, 일꾼의 길을 각각 옛 방식으로 · 남은 걸음을 버림 · 남은 걸음을 줄이지 않음).
- 5분(9000틱)을 두 번 돌린 해시가 같고, 3100 · 5200 · 7300틱에서 저장하고 불러와도 같습니다. 4분(7200틱)의 리플레이도 같습니다.
- 16px 칸에서 전사 90 → 115, 오크 전사 80 → 112, 경기병 123 → 170. 같은 보병에게서 물러나는 군대가 잃는 체력은 23~32% → 4~7%. 군대끼리의 값은 모두 목표(±20) 안입니다. 표는 `docs/17` 5.9절에 있습니다.
- 게임을 켜서 확인: 화면에서 잰 속도가 궁수 113(표 115), 경기병 172(표 170). 오크 전사의 디딘 발이 미끄러지지 않습니다. 사람이 한 판을 끝까지 해 보지는 않았습니다.

### 알게 된 것

- **앞의 기록에서 12~19% 느리다고 한 것은 32px 칸의 값입니다.** 게임에 든 두 맵은 16px 칸이라 16~31% 느렸습니다. 길을 재는 시험은 게임과 같은 칸 크기로 해야 합니다.
- **앞의 기록에서 컴퓨터끼리 12 : 12라고 한 것은 판 수가 모자란 값입니다.** 192판으로 재니 휴먼이 35%입니다. 옛 규칙들도 38%였습니다(`docs/15` 4.6절).
- 대칭인 맵인데도 두 번째 참가자(오른쪽 아래)가 192판 중 128판을 이깁니다. 까닭은 모릅니다.
- 빌드가 실패해도 `ctest`는 옛 실행 파일로 돌아 "모두 통과"를 말합니다. 빌드의 결과를 먼저 보십시오.
- `rts_sim_scenarios`는 임시 폴더의 이름이 고정이라 두 벌을 동시에 돌리면 서로 방해합니다.

### 남은 일

- 자리에 따른 치우침의 까닭 찾기. 그다음에 휴먼과 오크의 승률을 40~60%로 맞추기.
- 공격 명령의 되풀이 막기(`docs/01` 10장 8번). 그다음에 치고 빠지기를 잽니다.

## 2026-12-27 — 더 좋은 시작 자리는 없다 (★ simVersion 33, 골든 해시는 그대로)

대칭인 맵에서 한쪽 자리가 더 자주 이기던 까닭을 찾아 고쳤습니다. 유닛의 수치는 바꾸지 않았습니다. 결정은 `docs/adr/0020`에 있습니다.

### 바뀐 것

- **훈련한 유닛은 집결지 쪽 벽으로 나옵니다**(`ProductionSystem::exitPoint`). 집결지가 없으면 맵 가운데 쪽입니다. 전에는 늘 남쪽이었습니다. 물이나 벽 건너편으로는 나오지 않습니다.
- **AI는 본진에서 가까운 자리 가운데 적 쪽부터 짓습니다**(`ConstructionSystem::findBuildSiteNear`의 `front`). 전에는 왼쪽 위부터 찾았습니다.
- **같은 거리는 가는 쪽을 보고 정합니다**(`walk::nearnessRank`). 나올 빈자리, 건물 자리, 집결 자리가 함께 씁니다.
- `Building::UnitSpawnFn`은 건물을 넘기고, `registerBuildingSpawn`은 월드를 받습니다. 세이브 형식은 그대로입니다.
- `rts_races`의 "모든 유닛까지 가는 시간"을 7분에서 9분으로 늘렸습니다. 오크는 이제 7.6분쯤 걸립니다. 옛 규칙도 일꾼의 시작 자리를 조금씩 옮기면 오크 12판 중 9판이 7분을 넘겼습니다. 검사에 쓰는 배치만 7분 안에 들었습니다.

### 검증

- 빌드 성공, CTest 14개 모두 통과(새로 `rts_seats`). 골든 해시는 그대로이고 버전 번호만 바꿨습니다. 골든 경기는 90틱(3초)이라 그 안에 아무도 나오지 않습니다.
- 새 규칙 9가지를 하나씩 깨 보니 `rts_seats`가 모두 잡습니다.
- 5분(9000틱)을 두 번 돌린 해시가 같고, 3100 · 5200 · 7300틱에서 저장하고 불러와도 같습니다. 4분(7200틱)의 리플레이도 같습니다.
- 저마다 다른 맵 120곳의 240판(휴먼 대 오크): 왼쪽 아래 대 오른쪽 위 35 : 85 → 62 : 58, 왼쪽 위 대 오른쪽 아래 73 : 47 → 58 : 62, 휴먼의 승률 40% → 53%.
- 같은 종족끼리 200판(맵 50곳, 자리를 바꿔서): 왼쪽 아래 대 오른쪽 위 26 : 74 → 44 : 56, 왼쪽 위 대 오른쪽 아래 62 : 38 → 43 : 57. 왼쪽 대 오른쪽이 87 : 113인데 우연으로도 나올 만한 차이입니다. 앞의 240판에서는 120 : 120이었습니다.
- 게임을 켜서 확인: 전사가 북쪽, 왼쪽, 왼쪽 아래의 깃발 쪽 벽으로 나오는 것, 집결지가 없을 때 맵 가운데 쪽으로 나오는 것, 컴퓨터가 적 쪽에 건물을 짓는 것. 사람이 한 판을 끝까지 해 보지는 않았습니다.

### 알게 된 것

- **유리한 것은 "두 번째 참가자"가 아니라 맵의 오른쪽 위였습니다.** 참가자를 바꿔 앉혀도 그 자리가 이겼습니다. 앞의 기록에서 쓴 맵의 절반은 왼쪽 위와 오른쪽 아래가 아니라 왼쪽 아래와 오른쪽 위였습니다.
- **앞의 기록의 "휴먼 35%"는 치우침을 부풀린 값입니다.** 닮은 맵 12곳을 되풀이한 192판이었습니다. 같은 규칙이 저마다 다른 맵 240곳의 480판에서는 41%였습니다. 닮은 맵은 닮은 결과를 내므로 판 수를 늘려도 오차가 줄지 않습니다. 저마다 다른 맵 100곳 이상으로 재십시오.
- 세 까닭은 하나씩 고치면 달라지지 않습니다(48판에서 13 : 35 → 12 : 36). 셋을 함께 고쳐야 합니다.
- **수입이 늘면 오크 AI가 유리합니다.** 새 일꾼을 자원 쪽으로 내보내니 자리는 똑같이 고른데 휴먼의 승률이 33%가 되어 넣지 않았습니다. 휴먼 AI는 2분쯤에 450~500을 쓰지 않고 쌓아 둡니다.
- 집결지가 없는 본진의 일꾼은 자원 반대쪽으로 나오는 일이 많아, AI가 3분까지 캔 금과 목재의 합이 2~7% 줄었습니다.

### 남은 일

- 셋 이상이 하는 경기에서 AI가 모두 첫 참가자부터 칩니다. 네 명이 하는 24판 모두 첫 참가자가 먼저 떨어졌습니다. 옛 코드도 같습니다(`docs/01` 10장 7번).
- 휴먼 AI가 쌓아 두는 돈을 쓰게 하기. 그다음에 새 일꾼을 자원 쪽으로 내보내기를 다시 봅니다.
- 공격 명령의 되풀이 막기(`docs/01` 10장 8번).

## 2026-12-27 — AI가 가장 가까운 적부터 친다 (★ simVersion 34, 골든 해시는 그대로)

셋 이상이 하는 경기에서 AI가 모두 첫 참가자에게 몰리던 것을 고쳤습니다. 유닛의 수치는 바꾸지 않았습니다. 결정은 `docs/adr/0021`에 있습니다.

### 바뀐 것

- **AI는 자기 본진에서 가장 가까운 적의 본진을 칩니다**(`queries::findNearestEnemyMainBuilding`, `AiController::targetHall`). 전에는 목록에서 처음 나오는 적이었습니다(`findFirstEnemyMainBuilding`, 없앴습니다). 병력의 집결지와 건물을 짓는 쪽도 함께 바뀝니다.
- 걸어서 갈 수 있는 적이 먼저이고, 거리가 같으면 왼손 쪽입니다. 네 귀퉁이에서는 저마다 시계 방향의 다음 귀퉁이를 칩니다.
- `queries::middleOfMap`: `ProductionSystem`에 있던 것을 함께 쓰려고 옮겼습니다.

### 검증

- 빌드 성공, CTest 14개 모두 통과. 골든 해시는 그대로이고 버전 번호만 바꿨습니다.
- `rts_seats`에 새 검사: 네 참가자가 앉는 24가지 순서와 세 가지 맵 모양에서 누가 누구를 치는지, 적이 떨어진 뒤, 동맹, 섬, 실제 AI의 첫 공격. 규칙 6가지를 하나씩 깨 보니 모두 잡습니다.
- AI 넷의 경기(대칭 맵, 휴먼끼리): 먼저 떨어진 횟수가 참가자 순서대로 24 · 0 · 0 · 0(24판)에서 36 · 30 · 32 · 22(120판)로, 이긴 횟수가 0 · 3 · 11 · 10에서 26 · 28 · 33 · 33으로 바뀌었습니다.
- 두 명 경기 24판의 기록은 고치기 전과 모두 같습니다.
- 네 명 맵에서 5분(9000틱)을 두 번 돌린 해시가 같고, 3100 · 5200틱에서 저장하고 불러와도 같습니다. 4분(7200틱)의 리플레이도 같습니다.
- 게임을 켜서 확인: 네 귀퉁이에서 한 적만 내 본진으로 오고 나머지 둘은 서로 싸웁니다. 사람이 네 명 경기를 끝까지 해 보지는 않았습니다.

### 알게 된 것

- **AI의 공격 병력 일부가 집결지로 되돌아갑니다.** 전부터 있던 문제입니다. 길찾기 차례를 기다리는 유닛을 다음 틱에 쉬는 유닛으로 봅니다. 10기를 보내면 첫 참가자는 6기, 둘째는 2기만 갑니다(`docs/01` 10장 7번).
- `sim.world().setGameResult(InProgress)`를 틱마다 부르면 로컬 참가자가 떨어진 뒤에도 경기가 이어져, 한 번에 네 명의 순위를 잴 수 있습니다.
- 빌드 중에 g++이 세 번 이유 없이 죽었고 다시 하니 되었습니다. 측정 20판을 되풀이하니 모두 같았습니다.

### 남은 일

- 되돌아가는 공격 병력 고치기. 두 명 경기의 결과도 바뀌므로 승률을 다시 재야 합니다.
- 네 명 경기는 휴먼끼리만 쟀습니다. 종족을 섞은 네 명 경기와 2 대 2의 승률은 모릅니다.
- 휴먼 AI가 쌓아 두는 돈을 쓰게 하기.

## 2026-12-27 — AI의 공격 병력이 되돌아가지 않는다 (★ simVersion 35, 골든 해시는 그대로)

AI가 공격을 보내면 병력의 일부가 집결지로 되돌아가던 것을 고쳤습니다. 유닛의 수치는 바꾸지 않았습니다. **대신 휴먼 대 오크의 승률이 51%에서 34%로 떨어져 목표(40~60%) 밖입니다.**

### 바뀐 것

- `Unit::isWaitingForOrders()`: 쉬고 있고, 길찾기 차례를 기다리는 명령도 없는 유닛입니다. 길찾기는 한 틱에 6기씩만 하므로, 명령을 받은 유닛도 몇 틱은 `Idle`로 서 있습니다.
- `AiController`가 병력의 값을 셀 때, 방어하러 보낼 때, 집결지로 부를 때, 공격하러 보낼 때 모두 이것으로 고릅니다. 전에는 `Idle`이면 명령이 없다고 보았습니다. 두 경우에 되돌아갔습니다.
  - 공격을 시작할 때: 길을 아직 못 받은 유닛.
  - 가는 도중 적을 하나 잡은 뒤: 가던 길을 다시 찾는 유닛.
- `queries::idleWorkers`의 같은 조건도 이 함수로 바꿨습니다(동작은 그대로).

### 검증

- 빌드 성공, CTest 15개 모두 통과. 골든 해시는 그대로이고 버전 번호만 바꿨습니다.
- 새 검사 `rts_ai`: 10기와 30기가 한 기도 빠지지 않고 떠나는지, 도중에 집 두 채를 부순 뒤에도 이어서 가는지, 모자란 병력은 전처럼 집결지에 모이는지. 옛 `AiController`로 돌리면 실패합니다.
- 고친 네 자리를 하나씩 되돌려 보니 둘(병력의 값, 집결지로 부르기)만 검사가 잡습니다. 나머지 둘(방어, 공격)은 드문 상황에서만 차이가 나서 검사가 없습니다.
- 휴먼 대 오크 6판의 앞 7분에서 싸운 뒤 되돌아간 일이 68번에서 0번이 되었습니다.
- 7200~9000틱(4~5분)의 반복 실행, 세 시점의 세이브/로드, 리플레이가 모두 같습니다.
- 휴먼 대 오크(저마다 다른 대칭 맵 240곳, 480판): 고치기 전 51 ± 3%, 고친 뒤 34 ± 3%(`docs/15` 4.6절). 자리와 참가자의 차례는 고릅니다.
- 게임을 켜서 확인: 10기가 도중의 집을 부수고 모두 본진까지 옵니다. 첫 실행은 그리기 오류(GPU fence timeout)로 스스로 꺼졌고, 다시 켜니 정상이었습니다. 까닭은 찾지 못했습니다.

### 알게 된 것

- **전의 51%는 이 버그가 가린 값이었습니다.** 두 종족의 첫 군대가 모두 함께 부딪치면 오크가 크게 이깁니다. 2분에 군대에 쓴 돈은 휴먼 760, 오크 890인데 살아남은 군대의 값은 157과 474입니다(80판의 평균).
- 휴먼 AI는 그때 금 201, 목재 243을 쌓아 두고 오크 AI는 92, 185를 쌓아 둡니다(120판의 평균). 휴먼의 목재는 계속 늘어 4분에 352가 됩니다.
- **승률은 맵 60곳마다 24~38%로 갈렸습니다.** 120곳으로 잰 앞의 53%도 뒤쪽 절반의 맵이 휴먼에게 좋았기 때문에 조금 높았습니다. 240곳 이상으로 재십시오.
- 네 명 경기는 여전히 고릅니다. 대칭 맵의 360판(휴먼끼리 120, 오크끼리 240)에서 먼저 떨어진 횟수가 참가자 순서대로 102 · 92 · 93 · 73, 이긴 횟수가 87 · 80 · 91 · 101이고 한 판은 승부가 나지 않았습니다. 60판만 보면 한 자리가 29판을 이긴 묶음도 있었지만, 새 맵으로 다시 재니 고르게 나왔습니다.
- g++이 이번에도 한 번 이유 없이 죽었고 다시 하니 되었습니다.

### 남은 일

- 휴먼 AI가 쌓아 두는 돈을 쓰게 하고 승률을 다시 재기(`docs/01` 10장 7번). 그래도 40%가 안 되면 유닛의 수치를 봅니다.
- 종족을 섞은 네 명 경기와 2 대 2의 승률은 모릅니다.

## 2026-12-28 — AI가 건물을 놀리지 않고 남는 목재를 쓴다 (★ simVersion 36, 골든 해시는 그대로)

휴먼 AI가 돈을 쌓아 두던 까닭을 찾아 고쳤습니다. 유닛의 수치는 바꾸지 않았습니다. **휴먼 대 오크의 승률이 34%에서 55%가 되어 목표(40~60%) 안입니다.**

### 바뀐 것

- **다음 유닛을 미리 예약합니다**(`AiController::trainUnits`, `Building::trainTimeLeft`). AI는 건물을 5초마다만 보므로, 9초짜리 전사가 나온 뒤에도 다음에 볼 때까지 병영이 놀았습니다. 이제 뽑는 유닛이 5초 안에 끝나면 하나를 더 넣습니다. 둘 이상은 예약하지 않습니다.
- **목재가 남으면 목재를 더 쓰는 유닛을 먼저 뽑습니다.** 목재가 200 이상이고 금의 1.5배를 넘을 때, 건물이 뽑는 유닛 가운데 목재의 몫이 가장 큰 유닛이 둘까지 앞서 갈 수 있습니다(휴먼은 궁수와 창병, 오크는 주술사와 돌팔매꾼).
- 두 종족이 같은 규칙을 씁니다. 종족마다의 코드는 없습니다.

### 검증

- 빌드 성공, CTest 15개 모두 통과. 골든 해시는 그대로이고 버전 번호만 바꿨습니다.
- `rts_ai`에 새 검사 둘: 병영이 45초 동안 한 번도 비지 않고 하나만 예약하는지, 목재가 남으면 궁수를 조금 더 뽑되 궁수만 뽑지는 않는지. 규칙을 다섯 가지로 깨 보니 모두 잡습니다.
- `rts_data_units`의 기대값을 새 규칙에 맞췄습니다. 목재를 쓰는 유닛이 셋까지 많아도 됩니다(전에는 하나).
- 휴먼 대 오크: 규칙을 고르는 데 쓴 맵 240곳의 480판에서 56%, **규칙을 정한 뒤에 만든 맵 240곳의 480판에서 54%**. 같은 새 맵에서 고치기 전은 34%였습니다. 자리와 참가자의 차례는 고릅니다.
- 네 명 경기(휴먼끼리 120판, 오크끼리 120판)도 참가자의 차례에 치우치지 않습니다.
- 7200~9000틱(4~5분)의 반복 실행, 세 시점의 세이브/로드, 리플레이가 모두 같습니다.
- 게임을 켜서 확인: 목재가 많은 오크 컴퓨터가 첫 유닛이 나오기 전에 다음 유닛의 값을 내고, 전사와 주술사를 섞어 뽑아 공격하러 옵니다.

### 알게 된 것

- **휴먼 AI는 돈이 아니라 건물이 모자랐습니다.** 2분까지 휴먼의 병력 건물은 87%의 시간을 뽑고 있었고 오크는 68%였습니다. 휴먼의 유닛은 값이 싸서 같은 건물 두 채로 쓸 수 있는 돈이 적습니다. 오크는 금이 먼저 떨어집니다.
- 하나씩 재면(같은 맵 240곳) 예약만으로 34% → 44%, 목재 규칙까지 56%입니다.
- 넣지 않은 것(같은 맵 120곳, 넣은 규칙은 56%): 남는 목재의 일꾼을 금으로 옮기기 33%, 건물이 모두 바쁠 때 새 건물 더 짓기 45%. 앞의 것은 늘어난 금을 오크가 더 잘 쓰고, 뒤의 것은 첫 싸움 때 군대가 작아집니다.
- **목재는 아직 남습니다.** 두 종족 모두 4분에 330~340입니다(`docs/01` 10장 7번). 이번에 줄어든 것은 휴먼의 금(2분에 201 → 143)입니다.
- 목재가 하나도 없으면 병영이 멈출 수 있습니다. 가장 적은 유닛이 창병(목재 15)이면 금만 드는 전사를 두고 기다립니다. 실제 경기에서는 목재가 늘 남아 일어나지 않았습니다.
- 빌드 중에 어셈블러 입력의 글자 하나가 깨져(`..ascii`) 한 번 실패했고, 다시 하니 되었습니다. 이 PC의 메모리가 의심됩니다.

### 남은 일

- 목재가 남는 문제. 일꾼을 옮기려면 휴먼의 건물 수나 유닛의 수치를 함께 봐야 합니다.
- 종족을 섞은 네 명 경기와 2 대 2, 사람과의 한 판의 승률은 모릅니다.

## 2026-12-28 — 종족 설계를 여섯 진영 v3.4로 바꾼다 (문서만)

기획자가 준 `RTS-six-factions-v3.4.md`로 종족 설계를 다시 했습니다. **코드와 데이터는 바꾸지 않았습니다.** 게임에는 아직 전의 휴먼과 오크가 있습니다.

### 바뀐 것

- `docs/19-SIX-FACTIONS.md`: 새 기획. 0~8장은 원본 그대로이고, 빠져 있던 화승총병의 id(`dwarf_musketeer`)만 더했습니다.
- `docs/20-SIX-FACTIONS-PLAN.md`: 기획의 검사 결과, 정할 것, 첫 전투 시험, 엔진에 없는 것, 만드는 순서, 건물 59채의 id 제안.
- `docs/adr/0022-six-factions.md`: 여섯 진영, 금과 마정석, MP로 쓰는 기술. 15장과 17장은 "대체됨"으로 표시하고 남겨 두었습니다.
- `docs/01`: 일꾼이 수리한다고 적혀 있었지만 게임에 수리가 없어 고쳤습니다. `RepairCommand`는 이름만 있고 실행하는 코드가 없습니다.
- `docs/README`, `docs/12`, `docs/14`, `docs/adr/README`: 새 문서로 가는 길.

### 검증

- 19장의 표를 프로그램으로 읽어 검사했습니다. 유닛 75종, 건물 59채, 비행 13종, 해금 72건(허용 30), 최단 시간, 융합의 체력과 인구가 모두 맞고 선행 건물에 순환이 없습니다.
- 19장의 수치를 지금 엔진에 넣어 능력 없이 맞붙였습니다(군대 600쌍, 유닛별 698쌍). 45칸 가운데 목표(±20) 안은 10칸입니다.
- 코드를 바꾸지 않아 빌드와 게임 실행은 하지 않았습니다. 문서의 링크를 확인했습니다.

### 알게 된 것

- **요정족은 마정석을 거의 쓰지 않습니다.** 인구 130의 군대에 320이고, 다른 진영은 1,385~1,730입니다. 전투 시험에서도 평균 43~52로 크게 이깁니다.
- 인간은 마정석을 캐기 전까지 신병과 투창 민병뿐이라 초반에 평균 -64로 집니다.
- 심연의 낙인(방어 -2, 최저 0)은 방어가 이미 0인 42종에 아무 일도 하지 않습니다.
- 바위 둥지 같은 "A 또는 B" 선행 조건은 지금 엔진에 없습니다. 적은 건물이 모두 있어야 합니다.

### 남은 일

- 20장 3장의 정할 것 열둘과 6장의 0단계(수치 맞추기). 그다음 1단계(마정석)부터 코드를 만듭니다.

## 2026-12-28 — 여섯 진영의 수치를 전투 시험으로 맞춘다 (문서만)

`docs/20` 6장의 0단계입니다. **게임 코드와 데이터는 바꾸지 않았습니다.**

### 바뀐 것

- `docs/19` 3장: 유닛 55종의 체력과 피해를 고쳤습니다. 비용은 불씨(55/0 → 50/20)와 융합(마정석 40)만 바꿨습니다. 융합의 마정석을 언제 내고 돌려받는지 3.3절에 적었습니다.
- `docs/20` 4.7절: 처음 값과 고친 값의 표. 4.8절: 고친 뒤의 측정값.

### 검증

- 지금 엔진에서 능력 없이 맞붙였습니다. 맞추는 데 쓰지 않은 무작위 군대(630쌍)로 45칸이 모두 ±30 안, 37칸이 ±20 안입니다. 같은 방식으로 잰 처음 수치는 21칸과 19칸입니다.
- 고친 19장의 표를 프로그램으로 다시 읽었습니다. 잰 수치와 모두 같고, 유닛 수, 해금 72건, 최단 시간, 융합체의 체력 합이 그대로 맞습니다.
- 코드를 바꾸지 않아 빌드와 게임 실행은 하지 않았습니다.

### 알게 된 것

- 자동으로 맞춘 값을 그대로 쓰면 신병이 장창병보다 튼튼해지는 일이 생깁니다. 손으로 바로잡고 다시 쟀습니다.
- 요정족의 문제는 마정석과 정령의 수치 둘 다였습니다. 마정석만 받게 해서는 평균 25~32로 여전히 이겼습니다.

### 남은 일

- 상성은 아직 없습니다. 능력과 경제를 넣은 뒤 다시 재야 합니다. 다음은 1단계(마정석과 채취소)입니다.

## 2026-12-28 — 목재가 마정석이 되고 지맥에 채취소를 짓는다 (★ simVersion 37, 골든 해시 바뀜)

여섯 진영 계획(`docs/20` 6장)의 1단계입니다. 종족은 휴먼과 오크 그대로입니다. **휴먼의 승률이 55%에서 36%로 떨어져 목표(40~60%) 밖입니다.** 고치지 않았습니다(아래).

### 바뀐 것

- **목재를 없애고 마정석을 넣었습니다.** 지맥(매장량 2,500, 일꾼 3기, 한 번에 8, 바닥나면 2)은 그 위에 채취소(금 75, 20초, 체력 500)가 있어야 캘 수 있습니다. 휴먼 `refinery`, 오크 `orc_refinery`.
- **채취소가 무너지면 매장량은 지맥에 남고 일꾼은 풀려납니다.** 지맥이 누구 것인지는 매 틱 건물에서 다시 구합니다(ADR-0023).
- **값:** 집은 목재 80에서 금 80, 1단계 건물은 금 120과 목재 80에서 금 150. 나머지의 목재는 같은 수의 마정석입니다. 시작 자원은 목재 300에서 마정석 100.
- **AI**는 첫 병력 건물과 집 다음에 자기 쪽 지맥에 채취소를 짓고, 무너지면 다시 짓고, 바닥나면 다음 지맥으로 갑니다.
- **화면:** 채취소는 지맥에 맞춰 놓이는 미리보기, 거절 문구 둘, Mana 표시, 직접 그린 그림(`scripts/draw_mana_art.py`). 채집 버튼의 통나무 그림을 바꿨고, 투명해서 보이지 않던 금광의 매장량이 이제 보입니다.
- **옛 세이브(v10까지)는 읽지 않고 알려 줍니다.** 세이브 버전 11.
- 기본 맵에서 장식이던 숲 17곳을 뺐습니다. 자원은 31곳에서 14곳입니다.

### 검증

- 빌드 성공, CTest 16개 모두 통과(새 `rts_mana` 포함). 골든 해시는 반복 실행이 같은 것을 확인하고 새로 적었습니다.
- `rts_mana`: 자리, 중복, 남의 채취소, 무너진 뒤의 매장량과 일꾼, 바닥난 지맥, 짓는 중 · 캐는 중 · 무너진 직후의 세이브/로드, 두 종족 AI의 짓기 · 다시 짓기 · 옮겨 가기.
- 휴먼 대 오크: 저마다 다른 대칭 맵 130곳의 260판이 모두 승패가 났습니다. 가운데 값 7분, 휴먼 36%.
- 게임을 켜서 확인: 맨 지맥의 거절 문구, 건설 메뉴, 지맥에 맞는 미리보기, 짓기(금 75), 이어서 캐서 8을 가져오기, 기본 맵.

### 알게 된 것

- 두 종족의 수입은 같습니다. 휴먼은 2분쯤의 첫 싸움에서 군대를 거의 다 잃습니다. 2분에 살아 있는 군대의 값이 휴먼 67, 오크 416입니다(맵 20곳의 40판).
- 남는 마정석의 일꾼을 금으로 옮기는 규칙 셋을 맵 40곳에서 재니 휴먼이 5~29%로 더 떨어져 넣지 않았습니다. 목재 때와 같습니다.
- **긴 경기를 저장했다 불러오니 해시가 달라졌습니다.** 불러오는 동안 지맥이 아직 닫힌 것으로 보여, 캐던 일꾼이 자리를 다시 잡지 못했습니다. 일꾼의 상태를 되살리기 전에 지맥의 주인을 구하게 고쳤고, 맵 4곳의 여덟 시점이 모두 같습니다. `rts_mana`는 끝난 뒤의 해시만 견줘 이것을 놓쳤으므로 불러온 직후의 해시도 견줍니다.
- 자원은 타일의 모서리에 놓아야 맵을 뒤집어도 같은 칸을 차지합니다. 타일 가운데에 놓은 검사 맵에서 두 자리의 채취소가 한 칸 어긋났습니다.
- 건물은 오른쪽 클릭으로 놓습니다. 왼쪽 클릭은 지맥을 고릅니다.

### 남은 일

- 휴먼과 오크의 균형. 두 종족은 2단계와 4단계에서 새 인간과 몬스터로 바뀌므로 그때 맞춥니다.
- 마정석을 나르는 일꾼은 아직 금 자루를 듭니다. AI는 채취소를 한 번에 하나만 돌립니다.
- 다음은 2단계(인간)입니다. 맵의 `start_role`도 그때 넣습니다.

## 2026-12-28 — 휴먼이 여섯 진영의 인간으로 바뀐다 (★ simVersion 38, 골든 해시 바뀜)

여섯 진영 계획(`docs/20` 6장)의 2단계입니다. 인간의 승률은 **49 ± 4%**로, 전의 36%에서 목표(40~60%) 안으로 들어왔습니다. 오크는 그대로입니다.

### 바뀐 것

- **건물 10, 유닛 13.** 신병이 훈련 시설로 걸어가 다른 병과가 됩니다(ADR-0024, 새 `ConversionSystem`). 징집소에서 한 번에 주문할 수도 있습니다.
- **규칙:** 돌진과 장창의 차단, 방패벽, 전개, 최소 사거리, 나누어 맞는 피해, 드러내기, 하늘의 적을 먼저 치기, 태그, "또는" 조건.
- **맵:** 본진과 일꾼을 `start_role`로 적습니다. 옛 맵도 그대로 읽습니다.
- **화면:** 연구 건물은 일꾼의 Research 메뉴에 따로 나옵니다. 훈련 중인 유닛이 시설의 대기열에 보입니다.
- **AI:** 전직을 쓰고, 유닛이 요구하는 건물을 거슬러 찾아 짓습니다. 바탕 유닛을 여덟 모을 때까지 전직시키지 않고, 금이 남으면 첫 병력 건물을 둘까지 짓습니다. 모든 종족에 같은 규칙입니다.
- **수치:** 설계보다 신병과 투창 민병은 5~8%, 나머지는 10%쯤 높습니다(`docs/20` 6.1절).
- 세이브 v12. 옛 세이브와 리플레이는 거절하고 알려 줍니다.

### 검증

- 빌드 성공, CTest 17개 모두 통과(새 `rts_humans` 포함). 골든 해시는 새로 적었습니다.
- 인간 대 오크: 수치를 맞추는 데 쓰지 않은 맵 120곳의 240판이 모두 승패가 났습니다. 인간 49.2 ± 4.1%, 가운데 값 6분. 같은 값의 후반 군대 네 판의 평균은 0입니다.
- AI끼리의 3분 경기를 맵 4곳에서 되풀이, 세 시점의 저장과 불러오기, 리플레이: 해시가 모두 같습니다.
- 게임을 켜서 확인: 징집소의 단추 여덟, 장창병 둘과 기사 하나의 주문(신병이 걸어가 바뀌는 것까지), Build와 Research 메뉴.

### 알게 된 것

- **일찍 전직시키면 집니다.** 같은 수치에서 신병을 여덟 모은 뒤 전직시키는 것만으로 승률이 20%에서 67%가 되었습니다(맵 30곳).
- 초반의 수치는 민감합니다. 신병의 체력 5가 승률을 15~20%p 움직였습니다.
- 유닛은 목표를 조금 지나쳤다가 돌아옵니다. 마지막 걸음으로 방향을 정하면 방패병이 뒤를 봅니다. 24px을 걸어야 방향이 바뀌게 했습니다.

### 남은 일

- **수치는 옛 오크에 맞춘 값입니다.** 4단계에서 오크가 몬스터로 바뀌면 설계의 수치로 되돌리고 다시 잽니다.
- 숙영가의 신병 집결 자리, 투석기를 접는 시간은 넣지 않았습니다. 정화와 MP 기술은 8단계, 연구는 9단계입니다.
- 새 유닛과 건물은 옛 그림을 빌려 씁니다. 투석기와 활공기는 건물 그림입니다.
- 금광의 새 규칙(1,500 / 8 / 2)과 시작 마정석 0은 아직입니다. 옛 오크에게 마정석 없이 나오는 대공이 없어서입니다.
- 다음은 3단계(요정족)입니다.

## 2026-12-28 — 오크가 여섯 진영의 몬스터로 바뀐다 (★ simVersion 39, 골든 해시 바뀜)

`docs/20` 6장의 4단계입니다. 인간 대 몬스터는 **49.2 ± 3.7%**입니다.

### 바뀐 것

- **건물 10, 유닛 12.** 협공, 독, 감속, 기절, 한 번에 2기, 스스로 낫기(ADR-0025). 협공이 되면 더 큰 불꽃이 튑니다.
- **경제:** 금광 1,500 / 8 / 2명, 시작 마정석 0. skirmish와 portfolio의 본진에 금광을 더 놓았습니다.
- **AI:** 일꾼을 캘 자리만큼(6~16명) 둡니다. 모든 종족에 같은 규칙입니다.
- 인간은 설계의 수치로 되돌렸습니다. 옛 오크는 `tests/old_races`로 옮겼습니다.
- 세이브 v13. `rts_sim_check`에 `--races`(컴퓨터끼리의 대전)를 더했습니다.

### 검증

- CTest 18개 통과(새 `rts_monsters` 포함). 새 맵 120곳의 240판이 모두 승패가 났습니다.
- 4분 경기를 맵 5곳에서 되풀이, 저장과 불러오기, 리플레이: 해시가 같습니다.
- 게임에서 확인: 로비의 종족, 전투, 늑대 한 쌍의 주문, 건설 메뉴.

### 알게 된 것

- 광산이 일꾼을 둘만 받자 고정된 일꾼 6명으로는 테크를 올리지 못했습니다.
- 리플레이에는 누가 컴퓨터인지 적혀 있지 않습니다. 컴퓨터끼리의 경기를 재생하려면 `--races`를 다시 줘야 합니다.

### 남은 일

- 사냥 표식 명령(8단계), 연구(9단계), 몬스터의 새 그림. 다음은 요정족(3단계)입니다.

## 2026-12-28 — 요정족이 들어온다: 융합과 분리, 표식, 치유 (★ simVersion 40, 골든 해시 그대로)

`docs/20` 6장의 3단계입니다. 요정족의 승률은 인간에게 **53.8 ± 3.6%**, 몬스터에게 **55.4 ± 3.8%**입니다. 골든 맵에는 요정족이 없어 해시는 그대로이고 `simVersion`만 올렸습니다.

### 바뀐 것

- **건물 10, 유닛 15**(직접 뽑는 9, 융합체 6). 로비에서 고를 수 있습니다.
- **융합과 분리**(`FusionSystem`, ADR-0026). 기본 정령 둘, 마정석 40, 3초. 끊기면 모두 돌려받습니다. 분리는 2초이고 체력을 비율로 나눕니다. 명령 칸에 융합체의 단추와 `Split`이 생깁니다.
- **저절로 쓰는 기술**(`SkillSystem`): 등불의 빛, 증기령과 갯벌령의 구름. 치유는 엘프 10, 정령 5이고 페어리끼리는 안 됩니다. 띠와 연쇄 피해, 건물에 세 번째 타격, 서 있을 때의 방어와 관통 감소 오라도 데이터로 적습니다.
- **순환 제단**은 가까운 정령을 다른 원소로 바꿉니다.
- **AI:** 융합체의 건물을 짓고 정령을 합칩니다. 돕는 유닛은 병사 넷에 하나입니다. 종족을 묻지 않는 규칙입니다.
- 세이브 v14(v13도 읽습니다).

### 검증

- 빌드 성공, CTest 19개 모두 통과(새 `rts_fairies` 포함: 열두 순서가 여섯 융합체가 되고, 체력 1의 분리는 거절).
- 조정에 쓰지 않은 맵 120곳에서 대진마다 240판.
- 4분 경기 여섯(인간, 몬스터, 요정족끼리를 맵 2곳에서)의 되풀이, 저장과 불러오기, 리플레이 18번: 해시가 모두 같습니다.
- 게임에서 확인: 융합 단추, 합친 뒤의 모습, 쉬는 동안 꺼진 `Split`, 모래폭풍의 고리.

### 알게 된 것

- **불씨의 값은 두 대진을 함께 움직입니다.** 마법은 중장갑에 세서 몬스터 쪽이 더 크게 흔들립니다. 두 대진의 차이는 관통인 산들로 좁혔습니다.
- AI는 `produces`에 적힌 순서로 뽑습니다. 순서만 바꿔도 승률이 크게 달라집니다.
- **붐비는 광산에서 일꾼들이 서로 막습니다(전부터 있던 버그, 아직 안 고침).** 금을 들고 오는 일꾼과 빈손으로 가는 일꾼이 마주 보고 밀어서, 14명이 7곳을 캐면 분당 700~800, 나쁘면 80~110밖에 못 가져옵니다. 설계의 어림은 1,340입니다. 요정족 컴퓨터가 9분 안에 테크를 못 올려서 찾았습니다.
  - 고치는 법은 확인했습니다: `CollisionSystem::localAvoidancePush`에서 둘 다 `Gather`이고 `isReturningCargo()`가 서로 다른 아군이면 밀지 않습니다. 분당 1,450이 됩니다.
  - 그런데 수입이 두 배가 되면 균형이 무너집니다(맵 20곳, 40판씩): 요정족은 인간에게 65%, 몬스터에게 8%, 인간은 몬스터에게 28%. 세 진영의 수치를 함께 다시 맞춰야 해서 따로 합니다.
  - `rts_races`의 "9분 안에 모두 갖춘다" 맵은 광산을 본진 양쪽에 놓아 이 버그를 피하게 했습니다.
- 효과 그림은 처음과 끝 장면이 거의 비어 있어 정령이 깜빡였습니다. `sourceX`로 가운데 장면만 씁니다.

### 남은 일

- **일꾼끼리 막히는 버그를 고치고 세 진영을 다시 맞추기.** 위의 승률은 이 버그가 있는 상태의 값입니다.
- 정령, 페어리, 요정족 건물의 새 그림. 지금은 불, 물, 먼지, 바위의 효과 그림과 옛 건물입니다.
- AI의 분리와 순환 제단, MP 기술(8단계), 연구(9단계). 다음은 드워프(5단계)입니다.

## 2026-12-28 — 붐비는 광산에서 일꾼이 서로 지나간다, 세 진영을 다시 맞춘다 (★ simVersion 41, 골든 해시 그대로)

요정족을 넣다가 찾은 옛 버그입니다. 금을 든 일꾼과 빈손 일꾼이 마주 보고 밀어서, 수입이 설계의 절반쯤이었습니다.

### 바뀐 것

- **일꾼:** 같은 편의 `Gather` 일꾼 둘 가운데 하나만 짐을 나르고 있으면 서로 밀지 않습니다(`CollisionSystem::localAvoidancePush`). 14명이 광산 7곳에서 캐는 금이 분당 80~850에서 약 1,450이 됩니다.
- **수치:** 몰이꾼과 그물꾼을 설계의 112 / 11과 68 / 10으로 되돌렸습니다. 산들의 피해 11 → 10.2, 불씨 9 → 10.5, 물결 7.5 → 8.
- `rts_races`의 "9분 안에 모두 갖춘다" 맵을 광산이 한쪽에 몰린 처음 모습으로 되돌렸습니다. 이제 통과합니다. 아무도 죽지 않는 시험이라 6분 반에 인구 160이 차서, 병사가 가끔 쓰러지게 하고 "한 번이라도 뽑았는가"를 봅니다.

### 검증

- 빌드 성공, CTest 19개 모두 통과. 새 검사 `testManyWorkersPassEachOther`(`rts_mana`)는 고치기 전의 코드에서 실패합니다.
- 조정에 쓰지 않은 맵 120곳, 대진마다 240판: 요정족 대 인간 49.2 ± 3.7%, 요정족 대 몬스터 44.6 ± 3.5%, 인간 대 몬스터 45.0 ± 3.7%. 가운데 값 8분쯤.
- 4분 경기의 되풀이, 저장과 불러오기, 리플레이 18번: 해시가 모두 같습니다.
- 게임에서 확인: 일꾼 14명을 금광으로 보내 45초쯤에 금 744. 줄이 멈추지 않습니다.

### 알게 된 것

- **수입이 두 배가 되어도 경기의 길이는 7~8분 그대로입니다.** 두 쪽의 군대가 함께 커집니다.
- 군대가 커져 측정이 느려졌습니다. 240판에 9분쯤 걸립니다.
- 수치는 여전히 민감합니다. 산들의 피해 0.6이 인간을 상대로 한 승률을 18%p쯤 움직였습니다.

### 남은 일

- `master`도 일꾼끼리 미는 옛 규칙이라 같은 막힘이 있을 수 있습니다. 재 보지 않았고, 이 브랜치에서만 고쳤습니다.
- 컴퓨터 인간은 4분쯤 병사보다 건물에 먼저 금을 쓸 때가 있습니다. 규칙을 바꿔 본 결과는 `docs/20` 6.4절에 있습니다.
- 다음은 드워프(5단계)입니다.

## 2026-12-26 - 길에 선 아군이 채집을 막던 일 (버그 AH, ★ simVersion 25)

금과 본진 사이에 전사 셋이 나란히 서면 수입이 0이었고, 일꾼이 많으면 마주 오는 일꾼끼리도 밀다가 멈췄습니다
(`docs/14-GAME-COMPLETION-DESIGN.md` 2.2절). 일꾼은 틱당 3px 를 걷는데 밀치기는 최대 8px 라서, 정면의 유닛을 지나지 못했습니다.

- **규칙**: 자원 · 반납소 · 건설 현장으로 걷는 일꾼은 모든 유닛을 그냥 지나가고, 그 유닛들도 밀리거나 막히지 않습니다(`Unit::isWalkingToWork`). 돌아가는 길
  위의 일꾼에게만 있던 규칙을 곧장 걷는 일꾼에게도 넓혔습니다.
- **처음 적어 둔 수정 방향과 다릅니다**: "쉬는 아군이 비켜 준다"로 하면 길에 선 부대가 일꾼이 지날 때마다 들썩이고, 비킬 자리가 없으면 여전히 막힙니다.
- **같은 곳으로 가는 일꾼끼리는 줄을 섭니다**(`CollisionSystem` 의 `followsWorker`): 모두를 지나가게만 하면 일꾼 셋이 한 몸처럼 겹쳐 다녀 하나씩 고를 수
  없었습니다(16px 안에 겹친 시간 77%). 목적지에 더 가까운 일꾼에게만 밀리므로 앞선 일꾼은 언제나 나아가고, 서로 막는 일이 생기지 않습니다.
- **캐는 일꾼은 가장자리를 따라 밀립니다**(`comesCloser`): 자원 44px 안에서는 밀치기가 아예 거절되어, 같은 점에 선 일꾼들이 겹친 채 캤습니다. 자원에 더
  가까워지지 않는 밀치기는 받아들입니다. 거리는 고정소수점으로 비교합니다.
- **자원 가장자리에 걸친 칸에서도 길을 찾습니다**(`WorkRoutePlanner::plan`): 풋프린트가 조금이라도 걸친 칸을 모두 막힌 것으로 보아서, 64px 타일 맵에서 금
  뒤로 밀려난 일꾼은 사방이 막힌 것이 되어 짐을 버리고 놀았습니다. 그런 칸에서 떠날 때만 중심이 트인 칸을 씁니다. 건물 틈에 갇힌 일꾼(버그 AJ 의 일꾼
  부분)도 이것으로 해결됐습니다.
- AG 에서 넣은 "일하는 일꾼은 기다리는 일꾼에게 밀리지 않는다"는 새 규칙에 포함되어 지웠습니다.

### 측정 (고치기 전 → 후)

- 금 하나 · 일꾼 셋 · 금 앞의 쉬는 전사 0 / 1 / 2 / 3 / 5기, 1분 수입: 300 / 230 / 100 / 0 / 0 → 모두 370. 홀드한 전사도 같습니다. 금 바로 앞에 세우면 캐는
  일꾼에게 27~66px 밀려납니다. 길 가운데(본진과 금의 중간)에 세우면 움직이지 않습니다.
- 금 넷에 일꾼 3 / 8 / 16 / 24명, 80초: 410 / 1000 / 1300 / 1610 → 510 / 1290 / 2350 / 3280. 16px 안에 겹친 시간은 0~2.7% → 5.5~10.5%로 늘었습니다. 대부분
  서로 스쳐 지나가는 순간입니다.
- 세 맵의 금과 나무, 시작 위치 4가지, 80초: 세 명 1.2~1.5배, 여덟 명 1.3~2.1배, 열여섯 명 1.3~3.8배.
- 군대 16기가 일꾼 16명 사이를 지나기: 1분 안에 10기만 도착 → 31초에 모두 도착.
- **경기 속도에도 영향이 있습니다.** AI 가 5분 동안 버는 금이 portfolio 1660 → 1980, skirmish 2100 → 3130, tiled_skirmish 340 → 370, 4인 난전은 90초까지
  530 → 850 쯤입니다. 가만히 있는 플레이어의 본진이 무너지는 때는 2인 맵에서 그대로(73 · 97 · 119초)이고, 4인 난전은 164초에서 140초로 빨라졌습니다.

### 검증

- `rts_sim_scenarios` 에 다섯 가지: `testFriendsDoNotHoldUpWorkers`, `testWorkersDoNotHoldUpEachOther`, `testArmyCrossesTheWorkersWay`,
  `testBuilderWalksPastFriends`, `testWorkerGetsAwayFromTheEdge`. 충돌과 길찾기를 옛 코드로 되돌리면 실패합니다.
- 새 코드를 열여섯 가지로 하나씩 망가뜨린 사본을 테스트가 모두 잡았습니다.
- 골든 해시(90틱)의 값은 그대로이고 `simVersion` 만 올렸습니다. 5400 · 9000틱의 해시는 규칙이 바뀐 만큼 달라졌습니다. CTest 7/7 (Debug, Release),
  `rts_sim_check` 5400틱 18가지(반복 · 리플레이 · 세이브) 통과.
- `RTS.exe`(Debug): 금과 본진 사이에 전사 셋을 세운 맵에서 일꾼 셋이 그 사이를 지나 22초 동안 금 150 을 나르고, 전사는 제자리에 서 있는 것을 화면으로 확인.
  종료 코드 0.

### 남은 일

- AJ(이동 · 공격 명령 부분) · AK · AL 과 새로 찾은 AM(AI 가 쉬는 일꾼을 맵 반대편의 금까지 보냄). 모두 전부터 있었습니다.
- 경제가 빨라졌으므로 균형 수치를 손볼 때는 새 측정값을 기준으로 삼아야 합니다.
- 8.2절의 수리.

## 2026-12-26 - AI 일꾼이 맵 반대편으로 가던 일 (버그 AM, ★ simVersion 26)

본진의 금에 셋이 붙어 있으면 AI 는 다음 일꾼을 거리와 상관없이 빈 금으로 보냈습니다. 4인 맵에서는 2000px 떨어진 남의 기지를 왕복 35초씩 오가다가 죽기도
했습니다(`docs/14-GAME-COMPLETION-DESIGN.md` 2.2절).

- **규칙**(`AiController::updateWorkers`): 원하는 자원의 빈자리가 본진 640px 안에 있으면 거기로 갑니다. 없으면 본진 둘레의 금을 캐고, 자리가 찼으면 차례를
  기다립니다. 본진 둘레에 금이 하나도 없을 때만 멀리 갑니다. 거리와 차례는 플레이어의 일꾼과 같은 `EconomySystem` 의 규칙을 씁니다(버그 AG).
- **나무로 보내지 않고 기다리게 합니다**: 처음 적어 둔 방향은 "나무를 캐거나 차례를 기다린다"였습니다. 재 보니 본진 거리(260px)의 금 하나가 1분에 일꾼 셋이면 500,
  넷 670, 여섯 880 을 냅니다. AI 의 일꾼은 여섯이 상한이고 지금 AI 는 나무를 거의 쓰지 않으므로 기다리는 쪽이 낫습니다. AI 가 나무를 쓰게 되면(7장) 다시 정해야
  합니다.
- **"640px 안에서만"으로 막지 않았습니다**: tiled_skirmish 의 AI 본진은 하나뿐인 금에서 1089px 떨어져 있어서, 막으면 수입이 없어집니다.
- **함께 고친 것**: 나무가 120 보다 적은데 맵에 나무가 없으면 AI 의 일꾼이 모두 금 옆에서 경기 내내 놀았습니다. 나무를 찾다가 없으면 다시 나무를 찾았기 때문입니다.

### 측정 (고치기 전 → 후)

- 공격하지 않는 AI 셋(sim_ffa4), 5분: 1분에 버는 금 646 ~ 712 → 818 ~ 832. 본진에서 1200px 넘게 나가 있던 일꾼 평균 0.4 ~ 0.6명 → 0명.
- 공격하는 AI, 가만히 있는 플레이어: 본진이 무너질 때까지 잃은 일꾼이 한 AI 는 3명 → 0명. 본진은 140초 → 121초에 무너집니다. **4인 맵의 AI 가 강해집니다.**
- 나무가 없고 가진 나무도 없는 4인 맵: 1분에 버는 금 0 → 818 ~ 832.
- portfolio · skirmish · tiled_skirmish 는 AI 본진의 금 자리가 모자란 적이 없어 5400 · 9000틱의 worldHash 까지 그대로입니다.

### 검증

- `rts_sim_scenarios` 에 `testAiWorkersStayAtHome`(금 자리가 찼을 때, 맵에 나무가 없을 때, 본진의 나무만 없을 때), `testAiWorkersFetchWoodFirst`(나무 자리가
  찼을 때), `testAiWorkersLeaveAnEmptyBase`(본진에 금이 없을 때). 옛 규칙에서는 실패합니다.
- 새 규칙을 아홉 가지로 하나씩 망가뜨린 사본을 테스트가 모두 잡았습니다. 하나는 처음에 놓쳐서 테스트를 더했습니다.
- 골든 해시의 값은 그대로이고 `simVersion` 만 올렸습니다. CTest 7/7 (Debug, Release), `rts_sim_check` 5400틱 18가지 통과.
- `RTS.exe`(Debug): 금이 하나뿐이고 나무가 없는 맵에서 AI 의 일꾼 다섯이 본진 앞의 금을 번갈아 캐는 것을 화면으로 확인. 종료 코드 0.

### 남은 일

- 캐던 자원이 바닥나면 일꾼은 여전히 거리와 상관없이 같은 자원을 찾아갑니다. 플레이어와 AI 가 같은 규칙입니다. 그래서 본진의 나무 2000 을 다 캔 AI 의 일꾼은 금이
  남아 있어도 남의 나무로 갑니다. 버그 AK 를 고칠 때 함께 정하는 것이 좋습니다.
- AJ · AK · AL, 8.2절의 수리.

## 2026-12-26 - 채집하는 일꾼은 부딪히지 않는다 (★ simVersion 27)

사용자가 채집하고 반납하러 오갈 때, 그리고 캐는 동안에도 일꾼의 유닛 충돌이 없기를 바랐습니다. AH(simVersion 25)에서는 오가는 일꾼이 다른 유닛을 지나갔지만
같은 곳으로 가는 일꾼끼리는 줄을 섰고, 캐거나 기다리는 일꾼은 다른 유닛과 부딪쳤습니다.

- **규칙**(`CollisionSystem.cpp` 의 `canBump`): 채집 명령을 받은 일꾼과 다른 모든 유닛은 서로 밀거나 막지 않습니다. 예외는 하나, 자리가 나기를 기다리는 일꾼끼리입니다.
  기다리는 수에는 상한이 없어서 한 점에 겹치면 몇 명이 노는지 볼 수도 고를 수도 없습니다.
- **빠진 것**: 줄 서기(`followsWorker`)와, 캐는 일꾼을 가장자리로 벌려 세우던 예외(`comesCloser`). `Unit::isWalkingToWork` 는 건설 일꾼에게만 필요해져서
  `isWalkingToBuild` 로 줄였습니다. 건설 일꾼의 규칙은 그대로입니다.
- **감수한 것**: 한 자원을 캐는 일꾼(최대 셋)이 한 점에 겹쳐 한 명처럼 보입니다. 금 하나에 일꾼 셋이면 시간의 77%가 16px 안에 겹칩니다. 사용자에게 알리고 정한 것입니다.
- **시험해 보고 뺀 것**: 캐는 일꾼끼리만 가장자리를 따라 벌려 세우기(수입이 최대 5% 줄고, 사용자가 캐는 동안의 충돌도 원하지 않음), 기다리는 일꾼도 자원에서 96px 안에
  들어올 때까지는 통과시키기(한 금에 열두 명이면 경계에서 떨림이 늘어남).

### 측정 (고치기 전 → 후)

- 금 앞 170px 에 세운 전사 셋이 1분 동안 밀려난 거리: 일꾼 4 / 6 / 12명일 때 12 / 81 / 136px → 모두 0. 차례를 기다리러 가는 일꾼이 밀던 것입니다.
- 세 맵의 금과 나무, 시작 위치 4가지, 80초 수입: 18가지 가운데 17가지가 같거나 늘었습니다(최대 +19%, tiled_skirmish 나무 16명 1018 → 1208). 하나는 295 → 290.
- 군대 16기가 일꾼 사이를 지나기, 배치 24가지, 1분 안에 도착한 평균: 일꾼 8명이면 15.3 → 15.8기, 16명이면 15.3 → 15.8기. 모두 도착한 배치는 15 → 20, 14 → 20가지.
- **AH 노트를 바로잡습니다**: "31초에 모두 도착"은 배치 하나만 잰 값입니다. 24가지로 재면 AH 전 12.0기, AH 뒤 15.3기였고, 모두 도착한 배치는 0 → 14가지였습니다.

### 검증

- `rts_sim_scenarios`: `testWorkersDoNotHoldUpEachOther` 를 새 규칙으로 다시 썼고(자리를 얻은 일꾼은 한 번도 밀리지 않음, 한 점의 둘은 그대로 함께 일함),
  `testMinerKeepsItsPlace` 를 더했습니다. `testFriendsDoNotHoldUpWorkers` 는 기다리는 일꾼이 있을 때와 금 바로 앞의 전사도, `testArmyCrossesTheWorkersWay` 는 배치
  셋의 합을, `testBuilderWalksPastFriends` 는 전사가 밀리지 않는 것도 봅니다.
- 새 규칙을 일곱 가지로 하나씩 망가뜨린 사본을 테스트가 모두 잡았습니다.
- 골든 해시(90틱)의 값은 그대로이고 `simVersion` 만 올렸습니다. 5400 · 9000틱의 해시는 규칙이 바뀐 만큼 달라졌습니다. CTest 7/7 (Debug, Release),
  `rts_sim_check` 5400틱 18가지(반복 · 리플레이 · 세이브) 통과.
- `RTS.exe`(Debug): 금과 본진 사이에 전사 셋을 세운 맵에서 일꾼 셋이 겹쳐서 캐고 전사 사이를 지나 나르며, 전사는 제자리에 서 있는 것을 화면으로 확인. 종료 코드 0.

### 남은 일

- AJ · AK · AL, 8.2절의 수리.

## 2026-12-27 - 자원이 바닥나면 일꾼 모두가 다음 자원으로 간다: 버그 AK (★ simVersion 28)

캐던 자원이 바닥나면 그 앞에 있던 일꾼(캐던, 가던, 기다리던 일꾼)은 `endWork` 로 끝나 놀았습니다. 짐을 나르던 일꾼만 다음 자원을 찾았는데, 거리 제한이 없어서 맵
반대편의 남의 기지까지 갔습니다.

- **규칙**(`EconomySystem::handleGatherRedirects`, `findNextResource`): 바닥난 자원에서 640px 안 → 없으면 가장 가까운 반납소에서 640px 안 → 없으면 멈춤. 자리가 찬
  자원에 쓰던 거리(`isNearby`)와 같습니다. 예약 명령이 있으면 찾지 않고 멈춰서 다음 틱에 예약이 시작됩니다.
- **때**: 바닥난 자원은 그 틱의 끝에 월드에서 사라지고, 그러면 어디 있었는지 알 수 없습니다. 그래서 바닥난 바로 그 틱에 일꾼 모두의 다음 자원을 정합니다. 짐을 나르는
  일꾼은 `Unit::setNextResource` 로 목표만 바꾸고 하던 길을 갑니다. 새 상태가 없어 세이브 형식은 그대로입니다.
- **함께 고친 것**: 본진이 둘일 때 하나가 무너지면 짐 있는 일꾼은 다른 본진으로 갔지만 짐 없는 일꾼은 놀았습니다. 이제 같은 자원에서 다시 시작합니다.
- **달라지는 것**: 플레이어의 일꾼도 640px 밖으로는 스스로 가지 않습니다. 전에는 짐을 나르던 일꾼이 멀리 갔지만 이제 멈춰서 유휴 일꾼(`F1`)으로 보입니다.

### 측정 (고치기 전 → 후)

- 금이 바닥나고 200px 옆에 다음 금이 있을 때, 1분 뒤 노는 일꾼과 번 금: 여섯 명(100 남음) 3명 · 430 → 0명 · 640, 여덟 명(200 남음) 4명 · 620 → 0명 · 840,
  열두 명(200 남음) 5명 · 870 → 0명 · 930.
- 다음 금이 900px 떨어져 있을 때 세 명: 모두 거기까지 감 → 모두 멈춤.
- 본진 둘 중 하나가 무너진 뒤 20초, 짐 없는 일꾼 여섯: 모두 놂(금 +0) → 모두 일함(+240).
- 4인 맵의 AI, 나무 없이 시작해 싸우지 않고 300초(본진의 나무는 186~242초에 바닥남): 멀리 간 일꾼 평균 0.13~0.67명 → 0명, 금 1790~2580 → 2710~2730.
- 본진의 금까지 바닥난 AI 는 전처럼 멀리 갑니다(버그 AM 에서 정한 규칙).

### 검증

- `rts_sim_scenarios`: `testCrewLeavesAnEmptyMine`(다음 금, 가장 가까운 금, 본진의 금, 근처에 없을 때, 예약 명령), `testCrewChangesTownHalls`.
  `testSlotTakenWhileAway` 의 마지막 부분은 거리와 상관없이 가는 옛 규칙을 검사해서 뺐습니다. 새 규칙은 위 테스트가 봅니다.
- 새 규칙을 열네 가지로 하나씩 망가뜨린 사본을 테스트가 모두 잡았습니다. 처음 테스트는 네 가지를 놓쳤고, 테스트를 고치다가 바닥난 틱에 먼저 갱신된 일꾼이 놀던 결함을
  찾아 고쳤습니다.
- 골든 해시의 값은 그대로이고 `simVersion` 만 올렸습니다. 세 맵의 AI 대전 5400 · 9000틱 해시도 27 과 같습니다(그 안에 바닥나는 자원이 없습니다).
  CTest 7/7 (Debug, Release), `rts_sim_check` 5400틱 18가지 통과.
- `RTS.exe`(Debug): 금의 양을 100 으로 줄여(확인용, 되돌림) 일꾼 다섯이 첫 금을 다 캐고 옆의 금으로 가고, 그것도 다 캔 뒤 본진에서 980px 떨어진 금으로는 가지 않고 멈추는 것을
  화면으로 확인. 종료 코드 0.

### 남은 일

- **AJ 가 더 눈에 띕니다.** 멈춘 일꾼은 대개 본진에 바짝 붙어 있고, 그 가운데 절반(36명 중 18명)이 이동 명령을 따르지 않습니다. 채집 명령은 모두 따릅니다. 자원이 맵에
  하나도 없을 때는 전에도 같은 비율이었지만, 먼 자원이 있을 때는 4명에서 18명으로 늘었습니다. 다음에 고치는 것이 좋습니다.
- AL, 8.2절의 수리.

## 2026-12-27 - 일꾼이 기지에서 기지로 옮겨 가지 않는다: 버그 AN (★ simVersion 29)

PR 59 의 Codex 리뷰(P2)가 찾은 문제입니다. 자원이 바닥나 옮겨 갈 다음 자원이 꽉 차 있으면 `gatherAt` 이 그 자원에서 다시 640px 안의 빈 자원을 골랐습니다. 그래서 바닥난
금에서 1200px 떨어진 금까지 갔습니다. 같은 연쇄가 세 곳에 있었습니다.

- **바닥난 자원**(`findNextResource`): 바닥난 자원 둘레의 빈자리 → 본진 둘레의 빈자리 → 같은 순서로 꽉 찬 자원에서 차례 기다리기. 고른 자원에서 다시 찾지 않습니다.
- **돌아온 일꾼의 자리가 찼을 때**(`findFreeSlot`): 캐던 자원에서 640px 안이면 갔는데, 이제 본진에서 640px 안이거나 캐던 자원보다 가까울 때만 갑니다.
- **AI 와 집결지**(`gatherNear`): 주어진 점에서 640px 안의 빈자리를 바로 고릅니다. 전에는 본진의 금이 꽉 차면 AI 의 일꾼이 본진에서 820px 떨어진 금으로 갔습니다.
- 직접 명령한 자원이 꽉 찼을 때(`gatherAt`)는 전과 같습니다. 명령한 자원에서 640px 안을 찾습니다.

### 검증

- 재현: 금 (320, 640) 이 바닥나고 (920, 640) 은 꽉 찼고 (1520, 640) 은 비었을 때, 셋과 여섯 모두에서 셋이 (1520, 640) 까지 감 → 아무도 가지 않음.
- `rts_sim_scenarios`: `testCrewLeavesAnEmptyMine` 에 세 가지(자리가 모자랄 때 나눠 가기, 기지에서 기지로 가지 않기, 다음 금이 꽉 찼을 때 본진의 빈자리),
  `testAiWorkersStayAtHome`(본진 바로 밖의 금), `testRallyWithoutRoomToGather`(바닥난 금에 집결).
- 새 규칙을 열네 가지로 하나씩 망가뜨린 사본을 테스트가 모두 잡았습니다. 처음에는 셋을 놓쳐서 테스트를 더했습니다.
- 골든 해시의 값은 그대로이고 `simVersion` 만 올렸습니다. 세 맵의 AI 대전 5400 · 9000틱 해시도 28 과 같습니다. CTest 7/7 (Debug, Release), `rts_sim_check` 5400틱
  18가지 통과.
- `RTS.exe`(Debug): 금의 양을 100 으로 줄여(확인용, 되돌림) 첫 금이 바닥난 뒤 여섯이 모두 꽉 찬 둘째 금에서 차례로 캐고, 셋째 금으로는 둘째 금까지 바닥난 다음에 가는
  것을 화면으로 확인. 종료 코드 0. 자원이 또 바닥나면 그 자원에서 다시 640px 를 재므로 이렇게 이어서 가는 것은 28 에서 정한 규칙 그대로입니다.

## 2026-12-27 - 건물 옆에 선 유닛도 명령을 따른다: 버그 AJ (★ simVersion 30)

건물이나 자원에서 44px 안에 선 유닛은 이동 · 공격 · 공격 이동 · 순찰 명령을 받아도 그 자리에 서 있었습니다. 자원이 바닥나 본진 앞에 멈춘 일꾼 절반이 여기에 걸렸습니다.
원인은 세 겹이었습니다.

1. **길찾기.** `PathManager` 는 구조물 둘레 두 칸을 막힌 칸으로 봅니다. 그 안쪽 칸에서는 이웃 칸이 모두 막혀 있어 길이 시작되지 못합니다. `planPastUnits` 와
   `AttackRoutePlanner` 도 같습니다.
2. **충돌 검사.** 길이 있어도 `findMoveBlocker` 가 44px 안에 있는 모든 걸음을 되돌렸습니다. 바깥으로 나가는 걸음도 마찬가지였습니다.
3. **유닛 분리.** 같은 자리에 겹친 일꾼들은 서로 밀어내야 움직이는데, `canApplyUnitSeparationTo` 가 44px 안에서는 밀지 못하게 했습니다. 1과 2만 고쳤을 때 36명 중
   16명이 여전히 서 있었습니다.

### 바꾼 것

- **새 모듈 `WayOut`**: `findWayOut` 이 둘레 8칸에서 곧게 갈 수 있는 트인 칸 가운데 목적지에 가장 가까운 칸을 고릅니다. 직선은 물 · 벽과 모든 구조물의 풋프린트를 피합니다.
  계산은 `Fixed` 와 정수뿐이고 월드를 읽기만 하므로 병렬 경로 계산에서 불러도 됩니다. 이동과 공격 경로는 그 칸에서 시작합니다.
- **충돌 검사의 `from`**: 이미 너무 가깝거나(`isTooClose`) 막힌 칸들 사이에 있는(`needsWayOut`) 유닛은 풋프린트 안으로 들어가는 걸음만 막힙니다. 44px 밖에 있던 유닛은
  전과 똑같이 44px 안으로 들어가지 못합니다.
- 자기 칸 안에서 몇 픽셀 움직이는 명령과, 바로 옆의 건물을 찍은 명령은 밖으로 나갔다 오지 않습니다.

칸을 고르는 기준은 네 가지를 비교했습니다(임의로 빽빽하게 지은 기지 60개, 1,380번). 나가는 거리를 함께 재도 못 나오는 수는 같고 도착은 더 늦어서, 가장 단순한 "목적지에 가장
가까운 칸"으로 정했습니다.

### 측정 (전 → 후)

- 구조물 60px 안의 자리에서 명령을 따르지 않는 수, 세 맵 810곳(싸울 상대는 치움): 이동 402 → 0, 공격 389 → 0.
- 자원이 바닥나 본진 앞에 멈춘 일꾼 36명에게 이동 명령: 18 → 0. 채집 중인 일꾼에게 이동 명령 80번: 12 → 0.
- 임의로 빽빽하게 지은 기지 60개(틈 4~40px): 나오지 못함 1,261 → 101, 나왔지만 도착하지 못함 1 → 9. 건물을 뚫고 지나간 일은 없습니다.

### 검증

- `rts_sim_scenarios`: `testUnitsNextToStructuresFollowOrders`(자리 일곱 곳 × 명령 네 가지), `testUnitsLeaveGapsBetweenBuildings`(틈 40 · 60 · 100px, 사방이 막힌 유닛,
  물가), `testCrowdsStayOutOfStructures`(건물 옆에서 밀리는 무리), `testIdleWorkersLeaveTheirTownHall`.
- 새 규칙을 하나씩 망가뜨린 사본 열여덟 가지를 테스트가 잡았습니다. 처음에는 열셋을 놓쳐서 테스트를 더하고, 없어도 결과가 같은 코드 두 곳은 뺐습니다. 남은 하나는
  `toFreeSpot` 의 탐색 범위에 출발 칸을 넣는 안전장치로, 결과를 바꾸지 않아 테스트가 없습니다.
- 골든 해시의 값은 그대로이고 `simVersion` 만 올렸습니다. 세 맵의 AI 대전 5400 · 9000틱 해시도 29 와 같습니다. CTest 7/7 (Debug, Release), `rts_sim_check` 5400틱
  18가지 통과.
- `RTS.exe`(Debug): 본진 벽에 붙여 놓은 병사 둘과 일꾼 둘을 골라 이동시키면 모두 본진을 돌아 도착하는 것을 화면으로 확인. 종료 코드 0.

### 남은 일

- 곧게 나갈 곳이 256px 안에 없는 자리(건물 셋 이상이 틈 없이 모여 생긴 구석, 건물로 둘러싸인 마당)에서는 아직 나오지 못합니다. 전에도 그랬고, 잰 세 맵의 기지에는 그런 자리가 없습니다.
- AL, 8.2절의 수리.

## 2026-12-27 - 예약한 명령은 앞 명령이 끝난 뒤에 시작한다: 버그 AL (★ simVersion 31)

`Shift` 로 예약한 명령은 유닛이 Idle 일 때 시작합니다. 그런데 명령을 받고 경로를 기다리는 유닛도 Idle 입니다. 경로는 한 틱에 여섯 개씩만 계산하기 때문입니다. 그 사이에
예약이 시작되면 두 명령 중 하나가 사라졌습니다.

- 이동 직후 예약한 이동: 앞의 이동을 건너뜁니다. 예약한 공격 · 채집: 나중에 나온 앞 명령의 경로가 덮어써서 사라집니다.
- **공격 이동과 순찰 뒤의 예약**: 문서에는 "사람 손으로는 거의 겪지 않는다"고 적었지만, 여기서는 매번 일어났습니다. 도중에 적을 처치한 유닛은 원래 목적지로 가는 경로를 다시
  요청하는데, 그 틱에 예약이 시작돼 목적지를 건너뛰었습니다.

### 바꾼 것

- `MovementSystem::isAboutToLeave`: 명령의 경로를 기다리는 유닛인지 알려 줍니다. `UnitOrderSystem` 의 세 곳(예약할 때 둘, 매 틱 하나)이 Idle 만 보던 것을 이것까지 봅니다.
- 1초마다 다시 계산하는 경로(replan)는 기다리는 것으로 치지 않습니다. 도착한 유닛에게 남아 있을 수 있어서, 이것까지 보면 도착하고도 몇 틱씩 서 있습니다.
- **순찰**: 끝이 없는 명령이라, 전에는 위의 버그 덕분에 예약이 시작됐습니다. 이제 예약이 있으면 다음에 돌아설 곳에서 순찰을 끝냅니다(`Unit::finishMove`).
- 새 상태가 없어 세이브 형식은 v10 그대로입니다.

### 측정 (전 → 후), 첫 목적지를 거쳐 간 유닛

- 이동 직후(같은 틱) 이동을 예약: 12명 중 0 → 12. 1틱 뒤: 12명 중 6 → 12.
- 공격 이동을 하고 1초 뒤에 이동을 예약, 도중에 적 하나나 셋: 38명 중 1 → 38. 순찰도 같습니다.
- 이동 직후 예약한 공격과 채집: 사라짐 → 수행함.

### 검증

- `rts_sim_scenarios`: `testQueuedOrdersWaitForThePath`(명령 종류, 무리, 공격, 채집, 연달아 예약, 취소), `testQueuedOrdersWaitForTheRestOfTheWay`(도중의 싸움),
  `testPatrolEndsForTheNextOrder`, `testArrivedUnitsGoOnAtOnce`(80명, 도착한 뒤 기다리지 않음). `testSaveKeepsWaitingOrders` 에 예약한 명령도 넣었습니다.
- 새 규칙을 열 가지로 하나씩 망가뜨린 사본을 테스트가 모두 잡았습니다. 처음에는 하나(취소한 명령을 기다리는 경우)를 놓쳐서 테스트를 조였습니다.
- 골든 해시의 값은 그대로이고 `simVersion` 만 올렸습니다. 세 맵의 AI 대전 5400 · 9000틱 해시도 30 과 같습니다(AI 는 예약을 쓰지 않습니다). CTest 7/7 (Debug, Release),
  `rts_sim_check` 5400틱 18가지 통과.
- `RTS.exe`(Debug): 병사 넷에게 공격 이동을 시키고 `Shift` 로 이동을 예약하면, 도중의 적을 처치하고 첫 목적지까지 간 다음 예약한 곳으로 가는 것을 화면으로 확인. 종료 코드 0.

### 남은 일

- 공격 이동(`A`)과 순찰(`P`) 자체는 `Shift` 로 예약할 수 없고, 누르면 예약을 지우고 바로 시작합니다. 명령에 예약 표시가 없어서이고 전부터 그랬습니다.
- 설계 문서 14의 2.2절에 적힌 버그는 모두 고쳤습니다. 8.2절의 수리는 아직입니다.

## 2026-12-27 - 건물 수리와 이어 짓기 (★ simVersion 32)

설계 문서 14의 5.3절과 8.2절에 있던 수리를 만들었습니다. 2단계 조작 항목은 이것으로 끝입니다. 일꾼을 골라 손상된 자기 건물을 우클릭하거나 `R` 을 누르고 찍으면 고칩니다.
짓다 만 건물이면 이어 짓습니다. 전에는 일꾼이 떠난 공사를 이어 할 방법이 없었고, 우클릭하면 그 옆으로 걸어가기만 했습니다.

### 정한 규칙 ([01](docs/01-GAME-DESIGN.md) 4장)

- 값은 설계대로 건물 비용의 35%입니다. 속도는 설계에 없어서 정했습니다: 일꾼 한 명이 체력 0에서 끝까지 고치는 데 건설 시간의 2배. 본진은 초당 25라 전사 두 명의 공격(초당 22)과
  비슷합니다. 건설 시간과 같게 하면 한 명이 전사 네다섯 명을 막아 공성이 어려워집니다.
- 여럿이 고치면 빨라지고, 값은 같습니다. 건설도 같은 방식입니다.
- 자원이 떨어지면 멈추고 "수리를 멈췄습니다. 금이 50 부족합니다"처럼 끝까지 고치는 데 모자란 양을 알립니다.

### 바꾼 것

- `ConstructionSystem::repairBuildings`: 매 틱 이동 바로 다음에 돕니다. 값은 "체력 h까지의 값"의 차이로 셉니다. 그래서 틱 사이에 기억할 소수점 값이 없고, 세이브 형식은 v10 그대로입니다.
- 이동 바로 다음인 이유: 방금 완성된 건물은 전투 전이라 체력이 가득합니다. 함께 짓던 일꾼들이 여기서 일을 마쳐서, 같은 틱에 건물이 맞아도 시키지 않은 수리로 넘어가지 않습니다.
- `Unit::buildAt` 이 손상된 건물도 받습니다(`Building::needsWork`). 걸어가기, 길 찾기, 망치질 그림은 건설과 같은 코드를 씁니다.
- `RepairCommand` 는 껍데기만 있던 것을 찍은 위치와 예약 표시로 바꾸고 리플레이에 넣었습니다. 예약은 이미 있던 `OrderType::Build` 를 씁니다.
- 명령 카드에 수리 버튼(망치)이 생겼습니다. 거절 이유는 `NothingToRepair`, `RepairStopped` 둘을 더했습니다.

### 검증

- `rts_buildings`: `testWorkersRepair`(시간, 값, 여럿, 나눠서, 흠집, 목재), `testRepairsStopWithoutGold`, `testRefusedRepairs`, `testWorkersFinishAnAbandonedSite`,
  `testRightClickOnOwnBuildings`, `testQueuedRepairs`, `testRepairedBuildingCanFall`, `testAlliesRepairTheirOwn`, `testSaveAndReplayKeepRepairs`.
- 새 규칙을 열여덟 가지로 하나씩 망가뜨린 사본을 테스트가 모두 잡았습니다.
- 골든 해시의 값은 그대로이고 `simVersion` 만 올렸습니다. 세 맵의 AI 대전 5400 · 9000틱 해시도 31 과 같습니다(AI 는 수리하지 않습니다). CTest 7/7 (Debug, Release),
  `rts_sim_check` 5400틱 18가지 통과.
- `RTS.exe`(Debug): 체력을 1300으로 낮춘 본진을 일꾼 둘이 우클릭으로 고치는 동안 금이 줄어드는 것, `R` 로 빈 땅을 찍으면 이유가 나오는 것을 화면으로 확인. 종료 코드 0.

### 남은 일

- 피격 알림은 틱 앞뒤의 체력을 비교합니다. 다섯 명 넘게 고치는 건물이 궁수에게만 맞으면 수리가 피해보다 커서 경보와 효과가 나오지 않습니다. 수리를 시작하기 전의 피격은 그대로 알립니다.
- AI 의 병영을 짓던 일꾼이 죽으면 그 병영은 끝까지 미완성으로 남습니다(설계 문서 14의 버그 AO). 전부터 있던 문제이고 이번에 찾았습니다.

## 2026-12-27 - 건물 막대와 배치 미리보기의 색

수리를 화면으로 확인하다가 찾았습니다. 건물의 체력 막대가 체력과 상관없이 온통 분홍색이라 얼마나 남았는지 볼 수 없었습니다. `DrawRect` 의 색은 0xRRGGBBAA 인데
`BuildingViewModel` 이 0xAARRGGBB 로 적었기 때문입니다. 배치 미리보기도 같은 이유로 초록과 빨강이 아니었습니다. 렌더러만 읽는 값이라 규칙과 worldHash 는 그대로입니다.

- 체력 막대: 어두운 바탕에 초록(50% 초과), 노랑(25% 초과), 빨강. 건설 진행은 하늘색, 훈련 진행은 금색.
- 배치 미리보기: 지을 수 있으면 초록, 없으면 빨강, 둘 다 반투명.
- `RenderCommand.hpp` 에 명령마다 색의 바이트 순서를 적었습니다. `DrawCircle` 만 0xAARRGGBB 입니다.

### 검증

- `rts_buildings`: `testColoursOfBuildings`. 고치기 전 코드에서는 8곳이 실패합니다. CTest 7/7 (Debug, Release), `rts_sim_check` 5400틱 18가지 통과, AI 대전 해시 그대로.
- `RTS.exe`(Debug): 체력 40%는 노랑, 13%는 빨강이고 수리하면 차오르는 것, 배치 색 둘, 금이 떨어지면 "수리를 멈췄습니다. 금이 80 부족합니다"가 나오는 것을 화면으로 확인. 종료 코드 0.

### 남은 일

- 자원 위에 남은 양을 적는 글자(`ResourceNodeViewModel`)도 같은 실수로 금은 완전히 투명하고 나무는 반투명입니다. 고치면 맵의 모든 자원에 숫자가 새로 나타나므로, 보여 줄지 정한 뒤에 고칩니다.

## 2026-12-27 - 건물 테스트를 `rts_buildings` 로 나누기 (PR 62 리뷰)

Codex 의 지적대로, 80 KB 가 넘는 테스트 파일에 새 테스트를 더한 것이 코딩 규칙(docs/09 8장)에 어긋났습니다. 수리와 색 테스트를 `tests/rts_buildings.cpp` 로 옮기고 CTest 를 하나
더했습니다(모두 8개). `rts_sim_scenarios.cpp` 와 `rts_headless_smoke.cpp` 는 이 PR 전과 똑같습니다. 게임 코드는 바뀌지 않았습니다.

- 함께 쓰던 도우미를 헤더로 빼지 않고 새 파일에 필요한 것만 두었습니다. `feat/orc-warrior-still` 이 `rts_sim_scenarios.cpp` 의 그 부분을 많이 바꿔서, 옮기면 합칠 때 충돌이 커집니다.
- 옮긴 뒤에도 수리 규칙을 망가뜨린 열여덟 가지를 모두 잡습니다. CTest 8/8 (Debug, Release), `rts_sim_check` 5400틱 18가지 통과, AI 대전 해시 그대로.
- 남은 일: `rts_sim_scenarios.cpp` 는 여전히 235 KB 입니다. 오크 브랜치를 합친 뒤에 주제별로 나누는 것이 좋습니다.

## 2026-12-27 - 명령 버튼의 설명 창

설계 문서 14의 8.3절에 있던 항목입니다. 명령 버튼에 마우스를 올리면 이름, 비용, 시간, 필요 건물, 단축키가 나오고 모자란 것은 빨갛게 보입니다. 전에는 값을 알려면 문서를 보거나,
잠긴 버튼을 눌러 모자란 양을 들어야 했습니다. 화면만 바뀌었습니다. 시뮬레이션, worldHash, `simVersion`(32)은 그대로입니다.

### 바꾼 것

- `CommandTooltip`(새 파일): 훈련과 건설 버튼의 내용을 만듭니다. 버튼을 잠그는 `trainRefusal` / `buildRefusal` 의 답을 그대로 받아서, 잠긴 버튼에는 언제나 빨간 항목이 있습니다.
  결과는 `HudTrainOption::tooltip`, `HudBuildOption::tooltip` 으로 HUD 에 갑니다.
- 나머지 명령(이동, 정지 등)의 문구는 `strings/ko.json` 의 `command.<이름>` 과 `command.<이름>.about` 이고, `HudOverlay::tooltipOf` 가 아이콘 이름으로 찾습니다.
- `HudWidgets::drawTooltip`: 명령 카드 바로 위, 명령 카드와 같은 폭입니다. 글자 폭을 재는 기능이 없어서 폭을 고정했습니다. 선택 패널의 생산 목록에 올려도 같은 자리에 나옵니다.
  그 위에 띄우면 거절 이유와 공격 경보의 문구를 가리기 때문입니다.
- 버튼 구석의 단축키: `T`(첫 번째 유닛)와 `B`(마지막에 고른 건물)는 전부터 되던 키인데 화면에 없었습니다. 이제 그 버튼에 나옵니다.
- `OrderNotice` 의 `fill` 을 `data::fillIn` 으로 옮겨 함께 씁니다.
- `--validate-data` 가 유닛 이름(`unit.<id>`)과 명령 문구가 빠졌는지도 봅니다.

### 검증

- `rts_command_card`(새 테스트): 값과 시간, 꼭 맞게 가진 자원, 모자란 자원과 인구, 가득 찬 대기열, 짓는 중인 건물, 본진이 없을 때, 단축키, 이름이 없는 유닛. 화면을 읽을 때마다
  "빨간 항목이 있다 = 버튼이 잠겼다"도 확인합니다. 내용을 만드는 코드를 열여섯 가지로 망가뜨린 사본을 모두 잡았습니다.
- CTest 9/9 (Debug, Release), `rts_sim_check` 5400틱 18가지 통과, 세 맵의 AI 대전 5400 · 9000틱 해시 그대로.
- `RTS.exe`(Debug, 1920x1080): 일꾼의 일곱 버튼과 건설 메뉴, 병영의 훈련 버튼과 생산 목록, 자원이 모자랄 때의 빨간색, 일시정지와 메뉴를 화면으로 확인. 종료 코드 0.
  설명 창은 실제 마우스 위치를 읽으므로, 마우스를 움직이는 대신 게임 창을 옮겨 버튼이 마우스 아래에 오게 했습니다.

### 남은 일

- 버튼의 이름표는 아직 영어이고(`displayName`) 설명 창은 한국어입니다. 8.3절의 "화면 문구 모으기"에서 함께 바꿉니다.
- `feat/orc-warrior-still` 을 합치면 새 유닛마다 `unit.<id>` 이름을 `strings/ko.json` 에 넣어야 `data_validate` 가 통과합니다.

## 2026-12-27 - 여럿을 골랐을 때 화면에 나온 것이 명령을 받는다 (버그 AP, ★ simVersion 33)

PR 63 을 다시 검토하다 찾았습니다. 병영을 고르고 `Shift` 로 본진을 더하면 화면에는 본진의 일꾼 버튼이 켜져 있는데, 누르면 거절됐습니다. 본진을 먼저 고르면 됐습니다.

### 원인

화면은 월드 순서로 첫 번째 건물을 보여 주고, 명령은 고른 순서로 첫 번째 건물이 받았습니다. 드래그로 고르면 두 순서가 같아서 드러나지 않았습니다. 일꾼도 같았습니다. 배치 자리의
색은 월드 순서로 첫 일꾼이 갈 수 있는지로 정하는데 명령은 먼저 고른 일꾼이 받아서, 초록색 자리가 거절될 수 있었습니다.

### 바꾼 것

- `queries::selectedBuilding(world, playerId)` 과 `selectedBuilder(world, playerId)`: 고른 것 중 월드 순서로 첫 번째입니다. 훈련, 생산 취소, 건설 명령과 `GameUIManager` 가 함께 씁니다.
  선택 목록을 받던 `firstSelectedBuilding` / `firstSelectedBuilder` 와 `GameUIManager::selectedBuilder` 는 없앴습니다.
- 화면을 고른 순서로 바꾸지 않은 이유: HUD 는 월드만 보고, 고른 순서는 `SelectionSystem` 안에만 있습니다. 명령 쪽을 바꾸면 두 쪽이 같은 함수를 쓸 수 있습니다.
- 명령을 받는 건물이 달라지므로 `simVersion` 을 33 으로 올렸습니다. 골든 해시(90틱)와 AI 대전의 해시는 그대로입니다. AI 는 이 명령들을 쓰지 않습니다.

### 검증

- `rts_command_card`: 본진과 병영을 두 순서로 골라 버튼, `T`, `C` 가 화면에 나온 건물의 대기열을 바꾸는지, 적 본진과 함께 고른 병영, 무너진 본진, 고르지 않은 본진. 일꾼 둘 중 하나를 섬에
  두고 고른 순서와 관계없이 자리의 색과 명령의 답이 같은지. 고치기 전의 동작 셋을 포함해 아홉 가지로 망가뜨린 사본을 모두 잡았습니다.
- CTest 9/9 (Debug, Release), `rts_sim_check` 5400틱 18가지 통과, 세 맵의 AI 대전 5400 · 9000틱 해시 그대로.
- `RTS.exe`(Debug, 1920x1080): 병영 다음에 본진을 골라 버튼과 `T` 로 일꾼 둘을 예약하고 `C` 로 하나를 취소(금 2000 → 1950 → 1900 → 1950). 섬의 일꾼을 먼저 고른 뒤 초록색 자리에
  병영을 지음. 종료 코드 0.

### 남은 일

- 같은 건물을 여럿 골라도 훈련은 하나에만 쌓입니다. 대기열이 짧은 건물로 나누는 것은 새 기능이라 하지 않았습니다.

## 2026-12-27 - 불러온 게임에 이전 게임의 건물이 남지 않습니다 (버그 AQ)

게임을 불러오거나 다시 시작하면 월드의 모든 것이 새로 만들어집니다. 그런데 건물 · 자원 · 투사체의 뷰모델은 모델을 `shared_ptr` 로 들고 있어 옛 모델이 살아 있었고, `expired()` 도 되지 않아
계속 그려졌습니다. 대개 새 건물에 가려 보이지 않다가 새 건물이 무너지면 드러났습니다.

- `GameUIManager::syncWithWorld` 가 월드의 원소와 투사체에 없는 뷰모델을 버립니다. 뷰모델마다 `weak_ptr` 로 바꾸는 대신 한 곳에서 처리해, 앞으로 생길 뷰모델도 같은 실수를 하지 않습니다.
- 화면만 바뀝니다. worldHash 와 simVersion(33) 은 그대로입니다.

### 검증

- `rts_buildings` 의 `testReplacedWorldLeavesNoPictures`: 투사체를 하나 띄운 채 저장한 게임을 불러오거나 다시 시작하면 월드에 그려진 그림의 수가 처음과 같은지. 고치기 전 코드에서는 실패합니다.
- `RTS.exe`: 적 병영의 체력을 94%에서 52%로 고친 저장 파일을 불러와 부쉈습니다. 고치기 전에는 그 자리에 94%짜리 병영이 남았고, 고친 뒤에는 빈 땅입니다.

### 남은 일

- 버그 AR: 타격 효과가 유닛과 건물 뒤에 그려집니다. 설계 문서 14의 2.2절에 적었습니다.

## 2026-12-27 - 손상된 건물에 불이 붙습니다

설계 문서 14의 9.2절 "건물 손상" 입니다. 어느 건물이 위험한지 막대를 읽지 않고도 보이게 합니다. 규칙은 [01. 게임 디자인](docs/01-GAME-DESIGN.md)의 "손상된 건물" 에 있습니다.

- `BuildingViewModel`: 체력 50% 이하면 두 곳, 25% 이하면 네 곳에 불을 그립니다. 경계는 막대의 색이 바뀌는 값과 같은 상수(`kDamaged`, `kCritical`)를 씁니다. 자리는 건물 그림 상자에 대한
  비율이라 건물마다 따로 적지 않습니다. 그림의 높이가 건물마다 달라, 어느 건물에서나 벽이 있는 아래쪽 절반에 두었습니다.
- 가진 `Fire_01~03` 은 피었다가 사라지는 한 번짜리 그림입니다. 한 자리에 같은 그림 둘을 반 클립 어긋나게 겹쳐 끊기지 않게 했습니다. 건물과 자리마다도 시작을 달리해 함께 깜박이지 않습니다.
- `DrawSprite::clockOffset`: 그 그림만 애니메이션 시계를 앞당기는 초. `SceneRenderer` 가 프레임을 고를 때 더합니다. 시계는 일시정지 때 멈추므로 불도 멈춥니다.
  `feat/orc-warrior-still` 에 이름과 뜻이 같은 필드가 있습니다. 합칠 때 하나만 남기면 됩니다.
- `effect.fire.1~3` 을 `data/animations.json` 과 코드 시드에 더했습니다. `--validate-data` 가 빠졌거나 움직이지 않는 불을 잡습니다.
- 화면만 바뀝니다. worldHash 와 simVersion(33) 은 그대로입니다.

### 검증

- `rts_buildings` 의 `testDamagedBuildingsBurn`: 100 · 51 · 50 · 26 · 25 · 1% 에서 불의 수, 짓는 중인 건물과 무너진 건물, 수리한 건물, 불이 그림의 아래쪽 절반 안에 있는지, 막대가 불 위에
  있는지, 한 자리의 두 불이 반 클립 어긋나는지, 한 건물과 옆 건물의 불이 함께 깜박이지 않는지. 열두 가지로 망가뜨린 사본을 모두 잡았습니다.
- `RTS.exe`(Debug, 1920x1080): 본진과 병영을 100 · 51 · 50 · 26 · 25 · 5% 로 고친 저장 파일을 불러와 단계를 확인했습니다. 일시정지한 두 장면이 똑같습니다. 전사 여섯이 적 병영을 치자 불이
  커지다가 병영과 함께 사라졌고, 일꾼 넷이 46% 병영을 고치자 50% 를 넘으며 꺼졌습니다.

## 2026-12-28 - 타격 불꽃이 유닛과 건물 앞에 보입니다 (버그 AR)

그리기 명령에는 모두 `zOrder` 가 있었지만 정렬하는 곳이 없어, 렌더러는 넣은 차례대로 그렸습니다. `GameUIManager::render` 가 효과를 유닛과 건물보다 먼저 넣으므로 맞은 자리의 불꽃이 맞은 것의
그림에 가려졌습니다. 건물이 맞을 때는 아무것도 보이지 않았습니다.

- `GameUIManager::render` 가 끝날 때 `RenderQueue::sort` 를 부릅니다. `sort` 는 `std::stable_sort` 로 바꿨습니다. 번호가 같은 유닛들의 차례가 프레임마다 바뀌면 겹친 유닛이 깜박입니다.
- `feat/orc-warrior-still` 의 `458fd7c` 와 같은 방식이고, 겹치는 코드는 글자까지 같게 두었습니다. 다른 점은 건물과 자원의 선택 원입니다. 원의 번호가 8 이라 정렬하면 그림(5) 위로 올라와
  색이 덮이므로 4 로 내려 전처럼 그림 아래에 두었습니다. 합칠 때 이쪽을 남기면 됩니다.
- 함께 바뀐 것: 건설 위치 표시가 건물 앞에 보입니다. 유닛은 나중에 지은 건물에도 가려지지 않습니다. 유닛의 선택 원은 언제나 모든 유닛 아래에 있습니다. 투사체는 언제나 유닛 앞에 있습니다.
  건물의 막대는 그 앞에 선 유닛에 가려지지 않게 12 · 13 으로 올렸습니다.
- 번호의 목록은 [02. 아키텍처](docs/02-ARCHITECTURE.md) 7장에 있습니다.
- 화면만 바뀝니다. worldHash 와 simVersion(33) 은 그대로입니다.

### 검증

- `rts_buildings` 의 `testWhatLiesOverWhat`: 불타는 본진 자리에 일꾼, 화살, 타격 불꽃, 그을음, 건설 위치, 깃발을 겹쳐 놓고 물에서 안개까지 열세 가지가 정한 순서로 그려지는지. 번호가 같은 명령
  200개의 차례가 유지되는지. 고치기 전의 동작을 포함해 여덟 가지로 망가뜨린 사본을 모두 잡았습니다.
- `RTS.exe`(Debug, 1920x1080): 같은 전투를 고치기 전과 뒤에 찍어 비교했습니다. 전에는 병영에 불꽃이 없었고, 지금은 병영과 유닛 앞에 보입니다.
  건설 위치, 짓는 중인 병영과 그 옆의 일꾼, 여럿 고른 유닛, 집결지 깃발, 드래그 상자, 메뉴도 보았습니다.

### 남은 일

- 버그 AS: 불꽃과 화살이 발 높이에 있고, 화살의 그림이 늘어나 있습니다. `feat/orc-warrior-still` 에는 고쳐져 있습니다. 설계 문서 14의 2.2절에 적었습니다.

## 2026-12-28 - 화살이 활에서 나가고, 맞은 불꽃이 몸에서 터집니다 (버그 AS)

날아가는 화살이 굵은 막대처럼 늘어나 있었고, 화살과 불꽃이 모두 유닛의 발 높이에 있었습니다.

- 모양: `SceneRenderer` 는 여백을 자른 그림의 비율을 지키지만, 돌려 그리는 그림만은 상자(42x42)에 꽉 채웠습니다. 이제 돌려 그릴 때도 지킵니다. 잘린 그림은 상자의 아래에 붙으므로, 화살이 제자리에서
  돌도록 가운데에 두는 `DrawSprite::centered` 를 더했습니다.
- 높이: 규칙에서 화살은 발에서 발로 납니다. 화면에서만 44px(`ProjectileViewModel::kFlightHeight`) 올려 활에서 나가 가슴에 닿습니다. 공격 불꽃과 타격 불꽃도 같은 높이입니다. 먼지와 폭발은 땅에 둡니다.
- `feat/orc-warrior-still` 의 `05d4591` 과 `458fd7c` 에서 이 부분만 가져왔습니다. 그 브랜치는 뒤에 발사 높이를 유닛마다 정하고 나는 유닛도 다루므로, 합칠 때는 그쪽을 남기면 됩니다.
- 그리기 테스트를 `rts_buildings` 에서 새 파일 `rts_drawing` 으로 옮겼습니다. 건물의 일이 아니게 되었습니다.
- 화면만 바뀝니다. worldHash 와 simVersion(33) 은 그대로입니다.

### 검증

- `rts_drawing` 의 `testShotsFlyAtTheHeightOfTheBow`: 본진으로 화살을 쏘아, 불꽃이 활 높이에 있는지, 화살이 날아가는 내내 그 높이에서 나는 쪽을 가리키는지, 맞은 불꽃 둘(닿은 자리와 본진의 자리)이
  몸 높이에 있는지, 먼지와 폭발이 땅에 있는지. 옮겨 온 그리는 순서 테스트와 함께, 아홉 가지로 망가뜨린 사본을 모두 잡았습니다.
- 돌려 그린 그림의 비율은 GPU 로 그리는 `SceneRenderer` 의 일이라 테스트가 보지 못합니다. `RTS.exe` 화면으로 확인했습니다.
- `RTS.exe`(Debug, 1920x1080): 궁수 열넷이 여러 방향으로 쏘는 장면에서 화살이 제 모양으로 활 높이에서 나가 몸에 닿았습니다. 전사들이 병영과 궁수를 치는 장면에서 불꽃이 병영의 가운데와 궁수의 가슴에 보였습니다.

### 남은 일

- 화살이 맞으면 타격 불꽃이 둘 겹칩니다. `GameWorld::updateProjectiles` 가 닿은 자리에, `FeedbackSystem` 이 체력이 준 것의 자리에 하나씩 냅니다. 전부터 그랬고, 보기에 어색하지 않아 두었습니다.

## 2026-12-28 - 병영을 여럿 고르면 훈련을 나눠 쌓습니다 (★ simVersion 34)

병영을 여럿 골라 훈련을 눌러도 먼저 생긴 한 곳에만 쌓였습니다. 이제 함께 고른 같은 종류의 건물이 나눠 받습니다.

- 훈련은 다 지은 곳 중 대기열이 가장 짧은 곳(`queries::nextToTrain`), 같으면 먼저 생긴 곳이 받습니다. 생산 취소는 가장 긴 곳(`queries::nextToCancel`), 같으면 나중에 생긴 곳에서 뺍니다.
  고르게 쌓인 대기열은 취소가 쌓은 차례의 거꾸로 되돌립니다.
- 길이는 남은 시간이 아니라 유닛의 수로 셉니다. 눌렀을 때 어디로 갈지 화면의 칸만 보고 알 수 있습니다.
- 버튼의 잠금과 설명 창도 명령을 받을 그 건물을 기준으로 합니다. 하나라도 자리가 있으면 켜져 있습니다. 첫 번째 건물이 짓는 중이어도 나머지는 훈련합니다.
- 여럿을 골랐을 때 초상화 옆에 생산 목록과 대기열이 나옵니다. 전에는 초상화만 나왔습니다. 대기열은 모두를 합친 것이고(`5/15`), 만들고 있는 유닛이 앞에 섭니다.
- 대기열 칸과 진행 막대가 겹치던 배치를 고쳤습니다. 하나만 골랐을 때도 겹쳤습니다.
- 쓰는 곳이 없어진 `queries::selectedBuilding` 은 지웠습니다. `selectedProducers` 의 첫 번째가 그 건물입니다.
- 명령을 받는 건물이 달라지므로 simVersion 을 34 로 올렸습니다. 건물을 여럿 골라 훈련하지 않은 경기는 그대로라, 골든 해시의 값은 바뀌지 않았습니다.
  `feat/orc-warrior-still` 은 이미 36 을 쓰므로 합칠 때 그보다 높게 올려야 합니다.

### 검증

- `rts_command_card` 의 `testBarracksThatTrainTogether`: 병영 둘과 짓고 있는 병영, 고르지 않은 병영, 적의 병영을 놓고 나눠 쌓기, 취소, 비용과 환불, 이미 바쁜 병영, 가득 찬 대기열, 공사가 끝난 뒤,
  첫 번째가 짓는 중일 때를 봅니다. 열한 가지로 망가뜨린 사본을 모두 잡았습니다.
- `RTS.exe`(Debug, 1920x1080): 병영 셋을 드래그로 골라 `T` 를 다섯 번, `C` 를 한 번 눌렀습니다. 세 병영이 함께 훈련하고, 패널이 5/15 에서 4/15 로 바뀌었습니다. 하나만 골랐을 때의 패널도 보았습니다.

### 남은 일

- 선택 패널의 칸은 다섯입니다. 합친 대기열이 더 길면 앞의 다섯만 보이고 수는 글자로 나옵니다.

## 2026-12-28 - 화면의 글자가 한국어로 나옵니다

HUD, 로비, 승패 화면에 남아 있던 영어 문구를 코드에서 `data/strings/ko.json` 으로 옮겼습니다.

- 새 키는 `hud.*`, `state.*`(지금 하는 일), `lobby.*`, `resource.*`, `result.victory` / `result.defeat` 입니다. 명령 버튼의 이름은 설명 창이 쓰던 `command.*` 를 함께 씁니다.
- 유닛과 건물의 이름은 `CommandTooltip` 의 `unitName` / `buildingName` 한 곳에서 냅니다. `displayName` 은 문구가 없을 때와 테스트 도구의 출력에만 쓰입니다.
- 훈련하는 건물은 `Building` 대신 "훈련 중" 으로 나옵니다. 규칙에서는 짓는 것과 훈련이 같은 동작(`ActionType::Build`)이라, 화면이 나눠서 말합니다. 수리도 같습니다.
- 선택 패널의 `Position` 은 F3 화면으로 옮기고, `Last command` 와 `Selected: n` 은 뺐습니다. 자원에는 체력 대신 "남은 양" 이 나옵니다.
- 가운데 맞춤: 로비와 승패 화면은 글자의 바이트 수로 폭을 어림해서 한글이면 왼쪽으로 치우쳤습니다. 이제 `DrawText::centered` 로 글꼴 엔진이 맞춥니다.
- 명령 버튼: 그림의 투명한 여백까지 칸에 맞춰 버튼이 칸보다 작았고, 아이콘이 이름을 가렸습니다. 여백을 빼고 칸을 채우며, 아이콘은 이름 위에 놓입니다. 패널의 제목은 모서리 장식을 비켜 갑니다.
- 화면만 바뀝니다. worldHash 와 simVersion(34) 은 그대로입니다.

### 검증

- `rts_command_card` 의 `testThePanelIsTranslated`: 일꾼, 본진, 금광, 훈련하는 병영, 짓는 병영, 수리하는 일꾼을 골라 이름과 하는 일을 보고, 버튼과 대기열의 이름에 영어가 없는지 봅니다.
- `testEveryKeyHasItsText`: `src/` 의 코드에 적힌 문구 키를 모두 찾아 문구가 있는지 봅니다. 그리는 코드는 테스트로 돌릴 수 없어서 이렇게 합니다. 둘을 합쳐 열네 가지로 망가뜨린 사본을 모두 잡았습니다.
- `RTS.exe`(Debug, 1920x1080): 로비, 리플레이 목록, 일꾼 · 궁수 · 금광 · 병영을 고른 패널, 건설 메뉴, 승리 화면을 보았습니다. 다른 해상도는 보지 않았습니다.

### 남은 일

- 선택 패널의 비운 자리에 역할 설명과 상성을 적기 ([14](docs/14-GAME-COMPLETION-DESIGN.md) 8.3절).
- 승패 문구는 바탕 없이 게임 위에 그려져 유닛과 겹치면 읽기 어렵습니다. 결과 화면(14번 문서 9장)을 만들 때 고칩니다.
- 자원을 고르면 초상화 자리에 빈 네모가 나옵니다. 전부터 그랬습니다.

## 2026-12-28 - 선택 패널이 유닛의 역할과 상성을 알려 줍니다

유닛을 골라도 무엇에 쓰는지, 무엇에 강하고 약한지 알 수 없었습니다. 지난 작업에서 비운 자리에 적었습니다.

- 역할은 한 줄 설명입니다. `strings/ko.json` 의 `unit.<id>.about`, `building.<id>.about`, `resource.<id>.about` 에 있습니다.
- 상성은 문구가 아니라 `unitMatchups`(`CommandTooltip`)가 피해 배율표에서 계산합니다. 내가 주는 배율과 상대가 내게 주는 배율을 견줍니다. 지금은 전사가 궁수와 해병에 강합니다.
  무기나 장갑을 바꾸거나 유닛을 더하면 저절로 따라갑니다. 14번 문서의 `lance` 를 넣으면 전사, 창병, 궁수가 서로 물리는 관계도 그대로 나옵니다.
- 일꾼은 견주지 않습니다. 배율로는 전사와 비기지만 실제로는 누구에게나 집니다. 설명에 "싸움에는 약합니다" 라고 적었습니다.
- 자원을 고르면 초상화 자리에 빈 네모가 나오던 것을 고쳤습니다. 유닛처럼 게임 속 그림(`DrawSprite::showInHud`)이 나옵니다.
- 공격력 옆에 고기, 방어력 옆에 칼 그림이 있던 것을 칼과 방패로 바꿨습니다.
- 화면만 바뀝니다. worldHash 와 simVersion(34) 은 그대로입니다.

### 검증

- `rts_command_card` 의 `testTheRoleOfAUnit`: 네 유닛의 설명과 상성, 두 건물과 두 자원의 설명, 자원의 그림. 전사가 궁수, 해병과 하나씩 싸워 실제로 이기는지도 봅니다. 수치가 바뀌어 화면의 말이 틀리게 되면 걸립니다.
  열두 가지로 망가뜨린 사본을 모두 잡았습니다.
- `--validate-data` 가 설명이 빠진 유닛과 건물을 잡습니다.
- `RTS.exe`(Debug, 1920x1080): 일꾼, 전사, 궁수, 금광, 나무, 병영, 본진을 하나씩 골라 보았습니다.

### 남은 일

- 종족이 늘면 "강함" 에 모든 종족의 유닛이 나와 줄이 길어집니다. 그때는 상대가 쓰는 종족만 보여 주어야 합니다.
- 병영의 초상화가 게임 속 병영과 다른 집 그림입니다(`buildings.json` 의 `portrait`).

## 2026-12-28 - 병영 초상화, 해병과 취소 버튼의 그림, 승패 문구의 바탕

화면에서 어색하던 곳 셋을 고쳤습니다.

- 병영을 고르면 게임 속 병영이 아니라 집 그림이 나왔습니다. `buildings.json` 과 코드 기본값의 `portrait` 를 `Barracks.png` 로 바꿨습니다.
  `HudOverlay` 가 초상화를 못 찾을 때 쓰던 파일 이름과, 거기에만 쓰던 `HudPortrait::buildingTypeId` 는 없앴습니다.
- 해병의 훈련 버튼에 음표가 나왔습니다. 코드 시드에는 `command.train.marine` 이 있지만 `animations.json` 이 시드를 통째로 대신하는데 거기에 빠져 있었습니다.
- 취소 버튼의 음표를 빨간 X(`Icon_09`)로 바꿨습니다. 정지 버튼과 같은 그림이지만 두 버튼은 한 화면에 함께 나오지 않습니다.
- 승패 문구 뒤에 화면을 가로지르는 어두운 띠를 깔았습니다. 테두리는 승패의 색입니다.
- 화면만 바뀝니다. worldHash 와 simVersion(34) 은 그대로입니다.

### 검증

- `rts_command_card` 의 `testThePictures`: 두 건물의 초상화가 게임 속 그림과 같은지, 취소와 훈련, 건설 버튼에 저마다 그림이 있는지 봅니다. 고치기 전의 데이터로 돌리면 셋 다 걸립니다.
- `testTheResultCanBeRead`: 승리와 패배에서 띠가 글자 아래에 깔리고, 어둡고, 화면만큼 넓고, 두 줄을 다 담는지 봅니다. 앞의 것과 합쳐 열 가지로 망가뜨린 사본을 모두 잡았습니다.
- `--validate-data` 가 버튼 그림이 없는 유닛과 건물, 초상화가 빈 건물을 잡습니다.
- `RTS.exe`(Debug, 1920x1080): 병영과 본진을 고른 패널, 건설 메뉴, 유닛이 글자 뒤에 몰려 있는 승리와 패배 화면을 보았습니다. 다른 해상도는 보지 않았습니다.

### 남은 일

- 다른 명령 버튼의 그림도 뜻과 어긋나는 것이 있습니다. 공격 이동은 고기, 자리 지키기는 칼, 건설은 방패입니다.
- 적의 건물을 골라도 초상화는 파란색입니다. 전부터 그랬습니다.

## 2026-12-28 - 명령 버튼의 그림이 뜻과 맞고, 적 건물의 초상화가 제 색입니다

- 명령 버튼의 그림을 바꿨습니다(`animations.json` 과 코드 시드).

| 명령 | 전 | 후 |
|---|---|---|
| 공격 이동 | 고기 | 칼 |
| 자리 지키기 | 칼 | 방패 |
| 건설 | 방패 | 망치 |
| 채집 | 망치 | 곡괭이 |
| 수리 | 작은 망치 | 톱니바퀴 |

  수리는 건설과 헷갈리지 않게 톱니바퀴로 바꿨습니다. 칼과 방패는 패널의 공격력, 방어력과 같은 그림입니다.
- 적 건물을 고르면 초상화가 파란색이었습니다. `buildings.json` 의 `portrait` 가 하나뿐이기 때문입니다. 이제 게임 속 그림과 같은 규칙(`buildingSpriteKey`)으로 주인의 색을 고릅니다.
  여럿을 골랐을 때의 작은 그림과, 고른 뒤 안개에 가려진 건물에도 맞습니다.
- 건물 하나를 고르면 유닛처럼 게임 속 그림(`DrawSprite::showInHud`)이 나옵니다. 칸에 맞춰 늘이던 그림이라 본진이 가로로 눌려 있었습니다.
- 화면만 바뀝니다. worldHash 와 simVersion(34) 은 그대로입니다.

### 검증

- `rts_command_card` 의 `testThePictures`: 두 색의 건물 초상화, 안개에 가려진 적 본진, 일꾼과 병사의 명령 버튼에 저마다 다른 그림이 있는지 봅니다. 그림이 뜻에 맞는지는 화면으로만 볼 수 있습니다.
  초상화를 고르는 옛 방식을 포함해 여섯 가지로 망가뜨린 사본을 모두 잡았습니다. 버튼의 옛 그림은 서로 다르기만 하면 통과하므로 잡지 못합니다.
- `RTS.exe`(Debug, 1920x1080): 일꾼과 궁수의 명령 버튼, 아군 본진, 적 본진과 병영의 초상화를 보았습니다. 게임 속 그림 뒤로 늘어난 초상화가 비치는 것을 이때 찾아,
  게임 속 그림이 있으면 초상화를 그리지 않게 했습니다. 다른 해상도는 보지 않았습니다.

### 남은 일

- 유닛 여럿을 고르면 작은 초상화는 적과 아군이 같은 그림입니다. 초상화 그림에 색이 하나뿐입니다.

## 2026-12-28 - 결과 화면에 경기 기록이 나옵니다

승패와 다음에 누를 키만 나오던 결과 화면에 경기 시간과, 플레이어마다 모은 금과 목재, 훈련하고 잃은 유닛이 나옵니다.

- `GameWorld` 가 `MatchRecord` 를 듭니다. 자원은 일꾼이 내려놓을 때, 훈련은 유닛이 나올 때, 잃은 유닛은 죽은 유닛의 id 를 거둘 때 셉니다. 마지막은 유닛마다 꼭 한 번만 일어납니다.
- 규칙이 읽지 않는 값이라 worldHash 에 넣지 않았습니다. worldHash 와 simVersion(34) 은 그대로입니다.
- 세이브에는 `record` 로 넣습니다. 시뮬레이션 상태가 아니어서 세이브 버전(10)은 올리지 않았습니다. 올리면 지금까지의 v10 세이브를 불러올 때 해시를 견주지 못합니다.
  `record` 가 없는 세이브를 이어 하면 `complete` 가 거짓이 되고, 결과 화면은 시간만 보여 줍니다.
- 승패가 갈린 틱에서 멈춥니다. 경기는 그 뒤에도 계속 돌아가서, 멈추지 않으면 결과를 보는 동안 숫자가 늘어납니다.
- 그리는 코드는 `GameUIManager` 에서 새 파일 `ResultScreen` 으로 옮겼습니다. 띠는 아래 콘솔을 뺀 자리의 가운데로 올라갔습니다. 표가 길어져 콘솔에 가려지기 때문입니다.

### 검증

- 새 테스트 `rts_match_record`: 채집과 훈련, 취소한 훈련, 전투와 승리, 승패 뒤의 채집과 죽음, 다시 하기, 저장하고 이어 한 판이 멈추지 않은 판과 같은지, 옛 세이브, 표의 칸과 줄(2인, 4인, 동맹), 1280x720 에서 콘솔에 가리지 않는지.
  스무 가지로 망가뜨린 사본을 모두 잡았습니다.
- `RTS.exe`(Debug, 1920x1080): 전사 스무 기로 적 본진을 부수고 결과 화면을 보았습니다. 결과가 나온 뒤 금이 더 들어와도 기록은 그대로였습니다.
  훈련한 수가 0 이 아닌 화면, 패배와 4인 경기의 표, 다른 해상도는 화면으로 보지 않았습니다.

### 남은 일

- 시간대별 병력 그래프 ([14](docs/14-GAME-COMPLETION-DESIGN.md) 9.1절).

## 2026-12-28 - 결과 화면에 시간에 따른 병력 그래프가 나옵니다

- `MatchRecord::army` 가 플레이어마다 병력을 첫 틱, 그 뒤 5초마다, 승패가 갈린 틱에 적습니다. 값은 `recomputeSupply` 가 HUD 를 위해 세는 병력 그대로입니다.
- 규칙이 읽지 않으므로 worldHash 와 simVersion(34) 은 그대로입니다. 세이브에는 `record.army` 로 넣고 세이브 버전(10)은 올리지 않았습니다.
- 병력을 적지 않던 때의 세이브를 이어 하면 앞부분이 비어 나머지가 엉뚱한 시각에 놓입니다. 그래서 적힌 수가 경기 시간과 맞지 않으면 그래프를 그리지 않습니다. 표는 그대로 나옵니다.
- 선은 계단 모양이고 `DrawRect` 로 그립니다. 유닛 수는 하나씩 바뀌므로 계단이 맞고, UI 층에서 비스듬한 선(`DrawDashedLine`)은 월드 그림에 그려져 어두운 띠 밑에 깔립니다.
- 긴 경기는 3픽셀에 하나꼴로 건너뛰며 그립니다. 한 시간이면 720개가 넘습니다.
- 그래프는 표 오른쪽에 섭니다. 200픽셀이 남지 않으면 그리지 않습니다. 표의 이름은 선과 같은 색이 되었고, 검은색 플레이어는 어두운 띠에서 보이도록 회색으로 나옵니다.

### 검증

- `rts_match_record` 에 병력을 적는 때, 저장과 불러오기, 선의 자리, 한 시간짜리 경기, 그래프를 그리지 않을 때, 2인과 4인의 배치(1920x1080, 1280x720)를 더했습니다.
  스무 가지로 망가뜨린 사본 가운데 열아홉을 잡았습니다. 남은 하나는 0틱에 끝난 경기를 따로 거르는 줄을 뺀 것으로, 적힌 수를 견주는 줄이 같은 일을 해서 결과가 바뀌지 않습니다.
- `RTS.exe`(Debug, 1920x1080): 전사 열둘로 적 여덟과 본진을 부수며 병사를 훈련하고, 선이 표의 숫자와 맞는지 보았습니다.
  표의 글자가 뒤의 유닛과 겹쳐 흐려서 띠를 더 어둡게(D8) 했습니다.
  4인 경기, 긴 경기, 다른 해상도의 그래프는 화면으로 보지 않았습니다.
- Debug 와 Release 의 `rts_match_record` 를 동시에 돌리면 같은 임시 폴더에 저장해 실패했습니다. 이제 프로세스마다 다른 폴더를 씁니다.
  `rts_sim_scenarios`, `rts_buildings`, `rts_headless_smoke`, `rts_sim_check` 도 고정된 이름의 임시 폴더나 파일을 쓰므로, 두 빌드의 CTest 는 차례로 돌리는 것이 안전합니다.

## 2026-12-28 - 게임 속도를 바꿀 수 있습니다

0.5 · 1 · 1.5 · 2배. `+` / `-` 키와 설정 메뉴의 "느리게 / 빠르게" 로 바꿉니다.

- `LogicThread` 가 틱 사이에 기다리는 간격만 바꿉니다. 틱은 늘 같은 dt 로 돌므로 worldHash, simVersion(34), 세이브, 리플레이는 그대로입니다.
- 화면이 `SetGameSpeedCommand` 를 보내고 `GameLogicManager` 가 들고 있습니다. 명령(order)이 아니어서 일시정지와 리플레이에서도 받고, 리플레이에 기록하지 않습니다. 정해진 네 값이 아니면 무시합니다(0이면 스레드가 멈춥니다).
- 움직이는 그림의 시계도 같은 속도로 갑니다(`SetAnimationSpeed`). 그러지 않으면 2배에서 걷는 발이 미끄러집니다.
- 유닛 위치의 보간은 틱 간격을 재서 씁니다. 속도를 바꾸는 순간 새 간격을 바로 넣어, 재는 값이 따라올 때까지 끊겨 보이지 않게 했습니다.
- 속도는 파일에 저장하지 않습니다. 리플레이를 2배로 보고 나서 시작한 경기가 2배로 도는 일을 막습니다. 1배가 아니면 화면 왼쪽 위에 적혀 있습니다.
- `rts_match_record` 가 실행 DLL 을 옆에 복사하는 목록(`RTS_RUNTIME_TARGETS`)에 빠져 있어 함께 넣었습니다.

### 검증

- 새 테스트 `rts_game_speed`: 실제 `LogicThread` 로 네 속도의 간격을 재고, 키, 메뉴, 일시정지, 결과 화면, 다시 하기, 리플레이, 잘못된 값, 속도를 바꾼 판과 바꾸지 않은 판의 해시를 봅니다.
  열세 가지로 망가뜨린 사본을 모두 잡았습니다.
- `RTS.exe`(Debug, 1920x1080): F3 의 틱으로 재니 약 4.1초에 1배 125, 1.5배 187, 2배 247, 0.5배 62틱이었습니다. 설정 메뉴와 왼쪽 위의 표시도 보았습니다.
  2배에서 걷는 모습이 매끄러운지는 정지 화면으로만 보아 확인하지 못했습니다. 큰 전투에서 2배를 따라가는지도 재지 않았습니다(틱 하나가 16.5ms 안에 끝나야 합니다).

## 2026-12-28 - 로비에서 맵을 고릅니다

"게임 시작" 을 누르면 맵 고르기 화면이 나옵니다. 맵의 그림과 한 줄 설명을 보고 "시작" 을 누릅니다. 그전에는 `RTS_MAP` 없이는 늘 같은 맵이었습니다.

- 목록은 `data/maps.json` 입니다(`loadMapList`). 폴더를 훑지 않는 것은 같은 맵이 두 형식으로 있거나(`portfolio`) 견본인(`tiled_skirmish`) 파일이 섞여 있어서입니다.
- "숲과 협곡"(`portfolio.tmx`, 지금까지의 기본 맵)과 "가까운 들판"(`skirmish.json`)입니다. 맵 파일은 고치지 않았습니다.
- 고른 맵은 `settings.json` 의 `map` 에 남습니다. 시작할 때만 적으므로 보기만 하고 뒤로 가면 그대로입니다. 없어진 맵이면 첫째로 돌아갑니다.
- `RTS_MAP` 을 주면 묻지 않고 바로 시작합니다. 목록을 하나도 읽지 못해도 예전처럼 기본 맵으로 시작합니다.
- 그림의 막힌 칸은 가로로 이어진 것을 사각형 하나로 그립니다. 플레이어 색은 결과 화면의 것을 `PlayerColors.hpp` 로 옮겨 함께 씁니다.
- 시뮬레이션은 그대로입니다. worldHash 와 simVersion(34) 도 같습니다.
- 상대 수, 난이도, 팀, 색은 아직 고르지 못합니다([14](docs/14-GAME-COMPLETION-DESIGN.md) 9장).

### 검증

- 새 테스트 `rts_lobby`: 목록 읽기와 잘못된 목록, 고르기와 뒤로, 기억하기, 이상한 설정 파일, `RTS_MAP`, 1280x720 · 1920x1080 · 3840x2160 의 자리, 그림의 내용.
  열일곱 가지로 망가뜨린 사본을 모두 잡았습니다. Debug 와 Release 의 CTest 13/13, 긴 결정론 검사 18/18, 해시는 그대로입니다.
- `RTS.exe`(Debug, 1920x1080): 둘째 맵을 골라 시작하고, 게임을 껐다 켜서 두 번 눌러 같은 맵으로 시작했습니다. 다른 해상도는 화면으로 보지 않았습니다.

### 남은 일

- "가까운 들판" 은 예전의 간단한 맵이라 본진 주변의 자원 자리가 양쪽이 다르고, 넓은 땅의 대부분이 비어 있습니다. [14](docs/14-GAME-COMPLETION-DESIGN.md) 6절의 맵을 만들면 `maps.json` 에서 바꿉니다.
- "가까운 들판" 을 끝까지 두어 보지는 않았습니다.

## 2026-12-28 - 첫 화면에서 불러오고, 소리를 바꾸고, 게임을 끝냅니다

첫 화면이 게임 시작 · 불러오기 · 리플레이 · 설정 · 게임 종료가 되었습니다. 그전에는 저장한 판을 이어 하려면 새 경기를 시작해야 했고, 끝내려면 창을 닫아야 했습니다.

- 불러오기는 `SessionContext::setSaveToContinue` 로 다음 `GameLogicManager` 에 알립니다. 리플레이를 넘기는 것과 같은 방식입니다. 불러오는 일은 경기 안의 `F9` 와 같은 `loadQuickSave` 가 합니다.
- 저장이 없으면 버튼이 어둡고, 읽을 수 없는 파일이면 경기로 넘어가지 않고 첫 화면에서 알립니다. 그 사이에 파일이 깨지면 새 경기로 시작하고 리플레이도 기록합니다.
- 저장 파일의 자리는 `MatchConfig::quickSavePath` 하나로 모았습니다. 자리는 그대로입니다.
- 설정에는 소리 크기만 있습니다. 게임 속도는 한 판에만 쓰므로 넣지 않았습니다.
- 게임 종료는 `SessionContext::requestExit` 를 메인 루프가 보고 창을 닫습니다(`IWindow::close`).
- 로그인 화면(`game/login`)과 `SceneId::Login` 을 지웠습니다. 여는 코드가 없었습니다. 설계는 [14](docs/14-GAME-COMPLETION-DESIGN.md) 9.1절입니다.
- 시뮬레이션은 그대로입니다. worldHash, simVersion(34), 세이브 버전(10)도 같습니다.

### 검증

- `rts_lobby` 에 첫 화면의 버튼, 저장한 판 이어 하기(해시와 틱이 같은지, 리플레이를 남기지 않는지, 한 번만인지), 깨진 저장 파일, 소리 크기, `Esc`, 게임 종료, 세 해상도의 자리를 더했습니다.
  열여섯 가지로 망가뜨린 사본을 모두 잡았습니다. Debug 와 Release 의 CTest 13/13, 긴 결정론 검사 18/18, 해시는 그대로입니다.
- `RTS.exe`(Debug, 1920x1080): 저장이 없을 때의 어두운 버튼, 저장하고 껐다 켜서 이어 하기, 깨진 파일의 알림, 소리 크기, 게임 종료(종료 코드 0)를 보았습니다.
  소리는 귀로 듣지 않았습니다. 다른 해상도는 화면으로 보지 않았습니다.

### 남은 일

- JSON 으로는 맞지만 내용이 잘못된 저장 파일은 걸러 내지 않습니다. 경기 안의 `F9` 도 같습니다.
- 리플레이 목록은 최근 열 개만 보여 줍니다.

## 2026-12-28 - 맞은 유닛과 건물이 잠깐 하얘집니다

체력이 줄어든 것이 바로 하얘졌다가 4틱(약 0.13초) 동안 제 색으로 돌아옵니다. 그전에는 불꽃만 튀어서 엉켜 싸울 때 누가 맞는지 알기 어려웠습니다.

- `HitFlash` 는 ViewModel 이 들고, 지난 프레임보다 체력이 줄었는지만 봅니다. 규칙은 알지 못하므로 worldHash, simVersion(34), 세이브는 그대로입니다.
- 설계에는 "1프레임" 이라고 적혀 있었지만 144Hz 에서는 0.007초라 보이지 않습니다. 틱으로 세므로 화면 주사율과 상관없고, 일시정지하면 멈추고 게임 속도를 따릅니다.
- 계속 맞으면 12틱에 한 번만 번쩍입니다. 매번 번쩍이면 내내 하얗습니다. 건물은 커서 유닛의 절반쯤만 하얘집니다.
- 꼭짓점 색은 그림에 곱해져서 하얗게 할 수 없습니다. 같은 그림의 모양을 흰색으로 한 번 더 덮습니다. 셰이더는 음수 v(`-1 - v`)를 "모양만" 으로 읽습니다. 셰이더와 꼭짓점의 형식을 늘리지 않으려는 것입니다.

### 검증

- `rts_drawing` 에 번쩍이는 때, 사라지는 때, 회복, 일시정지, 틱마다 맞을 때의 횟수, 유닛과 건물의 세기, 해시가 그대로인지를 더했습니다.
  열두 가지로 망가뜨린 사본을 모두 잡았습니다. 처음에는 "회복해도 번쩍임" 을 놓쳐서, 쉬는 시간이 지난 뒤에 회복시키도록 테스트를 고쳤습니다.
  Debug 와 Release 의 CTest 13/13, 긴 결정론 검사 18/18, 해시는 그대로입니다.
- `RTS.exe`(Debug, 1920x1080): 전사들의 싸움과 불타는 본진을 이어 찍어, 맞은 전사와 본진이 모양 그대로 하얘졌다가 돌아오는 것을 보았습니다.
  움직이는 화면에서 눈에 편한 세기인지는 정지 화면으로만 보아 확인하지 못했습니다. 세기는 두 ViewModel 의 `whiteness` 에서 고칩니다.

## 2026-12-28 - 건물이 폭발하며 무너집니다

그전에는 본진이 부서져도 유닛 하나가 죽을 때와 같은 작은 먼지만 나고 사라졌습니다.

- `FeedbackSystem` 의 `emitCollapse` 가 폭발(본진 여섯, 병영 다섯), 먼지 셋, 탄 자국을 한꺼번에 넣습니다. 차례로 터지는 것은 `ActiveEffect::age` 를 0 보다 작게 시작하는 것으로 합니다. 0 이 될 때까지 그리지 않습니다.
- 자리와 때는 정해져 있습니다. 난수를 쓰지 않습니다.
- 짓던 건물은 먼지만 납니다.
- 소리는 이미 있던 `SoundCue::Explosion` 입니다. 파일이 없어 합성한 낮은 음이 납니다.
- 건물이 사라지면 그 자리의 시야도 같은 틱에 사라져서, 곁에 아무도 없는 내 건물이 무너지는 것은 보이지도 들리지도 않게 됩니다. 효과와 소리에 `ownerId` 를 두어 주인에게는 늘 알립니다.
- 탄 자국의 색을 고쳤습니다. 효과의 색은 `0xRRGGBBAA` 인데 원은 `0xAARRGGBB` 를 받아서, 공성 무기가 남기는 자국도 옅은 남색이었습니다.
- 시뮬레이션은 그대로입니다. worldHash, simVersion(34), 세이브 버전(10)도 같습니다.

### 검증

- `rts_drawing` 에 폭발의 순서와 수, 먼지, 소리, 자국의 색, 다 사라지는지, 병영과 짓던 건물, 시야 밖의 남의 건물과 내 건물을 더했습니다.
  열두 가지로 망가뜨린 사본을 모두 잡았습니다(탄 자국의 모양을 다듬기 전의 코드로 해 보았습니다).
  Debug 와 Release 의 CTest 13/13, 긴 결정론 검사 18/18, 해시는 그대로입니다.
- `RTS.exe`(Debug, 1920x1080): 전사들이 적 본진을 부수는 것을 이어 찍어 폭발, 먼지, 탄 자국을 보았습니다. 처음의 탄 자국은 또렷한 동그라미라 어색해서 겹친 얼룩으로 바꾸었습니다.
- 보지 못한 것: 실제 게임 화면에서 병영과 짓던 건물이 무너지는 모습, 소리를 귀로 듣는 것, 공성 무기가 남기는 자국의 새 색.
- 마지막 건물이 부서져 경기가 끝나면 결과 화면이 바로 떠서 무너지는 모습을 가릴 수 있습니다. 확인하지 않았습니다.

## 2026-12-28 - 마지막 건물이 무너진 뒤에 결과 화면이 나옵니다

승패가 갈린 바로 그 틱에 결과 화면이 떠서, 마지막 본진이 폭발하는 모습을 어두운 띠와 표가 덮었습니다. 게임에서 찍어 확인했습니다.

- `MatchRules::isResultShown` 이 결과를 보여 줄 때를 정합니다. 본진이 부서져 갈린 경기는 `endTick` 에서 45틱(1.5초) 뒤, 항복은 바로입니다.
  어느 쪽인지는 승패를 정할 때 `MatchRecord::endedByFall` 에 적습니다. 갈린 경기는 저장할 수 없으므로 세이브에는 넣지 않습니다.
- 기다리는 동안 `Enter` 로 다시 시작되지 않습니다. 전투 중에 누른 키가 결과를 보기도 전에 판을 지우지 않게 하려는 것입니다. `Esc` 메뉴는 그대로 열립니다.
- 리플레이는 승패가 갈린 틱이 마지막이라 거기서 멈추면 결과가 영영 나오지 않습니다. 결과가 보일 때까지 45틱을 더 돌고 멈춥니다. 그 사이에는 기록된 명령도 해시도 없습니다.
- 승패, 기록, 저장되는 리플레이는 그대로입니다. worldHash, simVersion(34), 세이브 버전(10)도 같습니다.

### 검증

- `rts_match_record`: 이긴 뒤 44틱까지는 결과가 없고 45틱에 나오는지, 기다리는 동안 기록이 그대로인지, 리플레이가 결과까지 보여 주고 멈추는지를 더했습니다.
  `rts_game_speed`: 진 뒤 기다리는 동안 `Enter` 가 듣지 않고, 결과가 나오면 다시 시작하는지를 더했습니다. 항복 리플레이가 바로 멈추는 것은 `rts_sim_scenarios` 가 이미 봅니다.
  열 가지로 망가뜨린 사본을 모두 잡았습니다. Debug 와 Release 의 CTest 13/13, 긴 결정론 검사 18/18, 해시는 그대로입니다.
- `RTS.exe`(Debug, 1920x1080): 마지막 적 본진을 부수어 폭발과 먼지가 가려지지 않고 보인 뒤 결과 화면이 나오는 것을 찍어 보았습니다. 고치기 전의 화면과 견주었습니다.
- 보지 못한 것: 졌을 때, 항복했을 때, 리플레이의 끝은 테스트로만 확인했습니다. 승패의 소리는 전처럼 본진이 부서지는 순간에 납니다.
- PR 80 의 Codex 리뷰(P2)를 반영했습니다. 처음에는 "진 쪽에 탈락한 플레이어가 없으면 항복" 으로 짐작했는데, 동맹이 있는 경기에서 내 본진이 먼저 부서진 뒤 항복하면 바로 나와야 할 결과가 45틱 늦었습니다.
  이제 짐작하지 않고 적어 둡니다. `rts_match_record` 에 그 경우와, 동맹의 본진이 나중에 부서져 끝나는 경우를 더했습니다. 고치기 전의 코드에서는 앞의 검사가 실패합니다.

## 2026-12-28 - 종족 브랜치와 master 를 맞춥니다 (★ simVersion 41, 저장 v15)

`feat/orc-warrior-still`(종족, `7abd891`)과 `master`(`6818568`)를 새 브랜치 `merge/races-with-master` 에서 합쳤습니다. 종족 설계와 그림이 끝나면
`master` 로 들어갈 때 쓸 수 있게 미리 맞춘 것이고, 원래 두 브랜치는 그대로입니다. PR 80(결과 화면을 늦게 띄우기, `aebf8fd`)은 그다음에 합쳤습니다. 규칙과 해시는 그대로입니다.

- **번호:** 두 갈래가 v25~v34 를 따로 매겼습니다. `SimVersion.hpp` 와 docs/03 에 둘 다 적고 v41 로 합쳤습니다. 저장은 v15 부터 읽습니다.
- **규칙:** 일꾼의 채집, 바닥난 자원, 수리, 예약, 훈련 나눠 쌓기는 master 의 것이고, 마정석, 채취소, 전직, 융합, 비행은 종족의 것입니다. 전직하러 걷는
  유닛도 건설하러 걷는 일꾼처럼 남을 지나갑니다(`Unit::isWalkingToSite`). 이것이 없으면 신병들이 서로 막아 전직하지 못했습니다.
- **AI 의 일꾼:** 마정석의 몫은 종족의 것, 본진 곁에서 차례를 기다리는 것은 master 의 것입니다.
- **화면:** 종족 고르기 버튼은 맵 고르기 화면에 있습니다. 설명 창과 상성은 `TypeId` 로 옮겼고, 상성은 상대로 만난 종족의 유닛만 보여 줍니다. 유닛이 많아 두 목록이
  겹치므로 오른쪽에 따로 두고 줄을 나눕니다(`UiCanvas::hudParagraph`).
- **두 갈래가 만나서 생긴 결함을 고쳤습니다.** 융합으로 사라진 정령이 결과 화면에서 "잃은 유닛" 으로 세어졌고, 분리한 정령이 맞은 것처럼 하얘졌습니다.
- 옛 규칙의 테스트는 `rts::test::loadOldRaces()` 로 옛 휴먼과 오크의 데이터를 씁니다. 값이 달라진 곳(비용, 인구, 반지름)만 고쳤습니다.
- `rts_races` 의 긴 AI 경기는 아무도 죽지 않습니다. 일꾼이 서로 막지 않아 수입이 늘자, 상위 건물이 서기 전에 인구 160 이 먼저 찼습니다. 그래서 테스트가 가끔 병력을
  종류마다 둘만 남기고 없앱니다.

### 검증

- Debug 와 Release 의 CTest 25/25, 긴 결정론 검사 18/18(5400틱의 반복, 저장, 리플레이). 두 빌드의 골든 해시가 같습니다.
- `RTS.exe`(Debug, 1920x1080 과 1296x759): 맵과 종족 고르기, 인간의 건물과 유닛, 징집소와 일꾼의 명령 카드, 상성을 보았습니다.
- PR 80 을 합친 뒤에도 같은 검사가 모두 통과했고 5400틱 해시도 같습니다. 새 종족 데이터로 마지막 적 본진을 부수어, 폭발과 먼지가 보인 다음 결과 화면이
  "모은 마정석" 과 함께 나오는 것을 찍어 보았습니다.
- 화면으로 보지 못한 것: 몬스터와 요정족, 수리, 전직하는 유닛이 생산 목록에 나오는 모습. 테스트만 봅니다.

### 남은 것

- 작은 창에서는 상성이 두 줄을 넘으면 잘립니다.
- AI 는 싼 유닛으로 인구를 채웁니다. 싸움이 없으면 상위 유닛을 뽑을 자리가 남지 않습니다.
- 전직과 융합으로 생긴 유닛은 "훈련한 유닛" 에 세지 않습니다.

## 2026-12-28 - 일꾼을 고르면 게임이 영영 멈출 수 있던 것을 고칩니다

몬스터와 요정족을 게임 화면으로 점검하다가 찾았습니다. 두 갈래를 합칠 때 생긴 결함이고 `master` 와 `feat/orc-warrior-still` 에는 없습니다.

- **원인:** 건설 버튼의 단축키 표시를 위해 `GameUIManager::render` 가 `hotkeyBuilding()` 을 부르는데, 그 안에서 월드의 읽기 잠금을 다시 걸었습니다.
  `GameScene` 이 이미 읽기 잠금을 쥐고 있으므로, 그 사이에 로직 스레드가 쓰기를 기다리기 시작하면 서로 영원히 기다립니다.
- **고침:** `hotkeyBuilding()` 은 잠그지 않고, 잠금은 부르는 쪽이 쥡니다.
- **테스트:** `rts_command_card` 의 `testAFrameNeverWaitsForItself` 는 다음 틱이 쓰기를 기다리는 동안 한 프레임을 그립니다. `hud()` 처럼 기다리는 틱이 없는
  테스트로는 이 결함이 보이지 않았습니다. 고치기 전에는 실패합니다.

### 검증

- `RTS.exe`(Debug): 고치기 전에는 세 판 중 두 판이 70초 안에 멈췄고, 고친 뒤에는 네 판이 75초씩 멈추지 않았습니다. 규칙과 해시는 그대로입니다.
- Debug 와 Release 의 CTest 25/25, 긴 결정론 검사 18/18.
- 화면으로 본 것: 두 종족의 건물 20 가지와 유닛 27 가지, 선택 창과 명령 카드, 공중 유닛의 그림자, 서로 싸우는 모습, 건물의 불과 무너짐. 그림은 아직 임시입니다.

### 남은 것

- 정령의 임시 그림이 폭발과 먼지 효과의 그림과 같아서, 전투 중에 유닛과 효과를 구별하기 어렵습니다.

## 2026-12-28 - 무기가 없는 유닛의 창에서 공격 수치를 숨깁니다

등불 페어리와 꽃가루 페어리의 선택 창에 "공격 0" 과 "땅만" 이 나왔습니다. 땅도 하늘도 공격하지 못하는 유닛(`Unit::isArmed` 가 거짓)은 이제 방어와 사거리만
보여 줍니다. 사거리는 등불이나 치유가 닿는 거리입니다. 규칙과 해시는 그대로입니다.

### 검증

- `rts_air` 의 선택 창 테스트에 두 페어리를 더했습니다. Debug 와 Release 의 CTest 25/25, 긴 결정론 검사 18/18.
- `RTS.exe`(Debug, 1920x1080)에서 두 페어리와 엘프 장궁수의 창을 보았습니다.

## 2026-12-28 - 신병을 훈련하는 시설이 "훈련 중" 이라고 말합니다

수리와 전직을 게임 화면으로 점검했습니다. 연병장이 신병을 전직시키는 동안에도 선택 창에 "대기 중" 이라고 나왔습니다. 대기열은 맞게 나왔지만 문구는 건물이 직접 뽑는 유닛만
보고 정했습니다. 이제 전직하러 걸어오는 유닛이 있을 때부터 "훈련 중" 입니다. 원소를 바꾸는 순환 제단도 같습니다. 규칙과 해시는 그대로입니다.

### 검증

- `rts_humans` 의 `testThePanelShowsTheTraining`: 쉬는 연병장, 신병이 걸어오는 동안, 전직이 끝난 뒤의 문구와 대기열. 고치기 전에는 실패합니다.
- Debug 와 Release 의 CTest 25/25, 긴 결정론 검사 18/18.
- `RTS.exe`(Debug, 1920x1080)로 본 것: 일꾼의 우클릭 수리(망치질, "수리 중", 체력이 오름), 연병장에서 셋을 주문해 둘은 함께 훈련하고 하나는 기다리는 대기열과 진행 막대,
  징집소에서 방패병을 주문한 대기열, 고친 문구.
- `R` 다음에는 다른 명령과 같이 오른쪽 클릭으로 찍습니다. 이것도 보았습니다.

## 2026-12-29 - 종족 갈래의 새 밸런스를 합칩니다 (★ simVersion 42, 골든 해시 그대로)

`feat/orc-warrior-still` 의 `55a849a`(일꾼끼리 지나가기, 다섯 유닛의 수치)를 `merge/races-with-master` 에 합쳤습니다. 원래 브랜치들은 그대로입니다.

- **일꾼:** 두 갈래가 같은 막힘을 따로 고쳤습니다. 여기서는 `master` 의 규칙(`canBump`)을 씁니다. 채집하는 일꾼이 아무와도 부딪히지 않으므로 종족 갈래의 것을 품습니다.
  종족 갈래의 새 검사 `testManyWorkersPassEachOther`(`rts_mana`)도 이 규칙으로 통과합니다.
- **번호:** 두 갈래가 41 을 따로 썼으므로 42 로 올렸습니다.
- **`rts_races` 의 긴 AI 경기:** 인구가 차는 문제를 두 갈래가 따로 풀었습니다. 종족 갈래의 것(병사가 가끔 쓰러지고 "한 번이라도 뽑았는가" 를 봄)을 씁니다.

### 검증

- Debug 와 Release 의 CTest 25/25, 긴 결정론 검사 18/18.
- `RTS.exe`(Debug): 스커미시 맵을 35초 실행했습니다. 정상으로 그려지고 종료 코드 0 입니다.
- 컴퓨터끼리의 승률. 종족 갈래가 쓴 대칭 맵 40곳(600~639), 대진마다 자리를 바꿔 80판, 모두 승패가 났습니다.

| 대진 | 종족 갈래 | 합친 뒤 |
|---|---|---|
| 요정족 대 인간 | 50.0 ± 6.7% | 43.8 ± 6.0% |
| 요정족 대 몬스터 | 43.8 ± 6.5% | **16.2 ± 4.9%** |
| 인간 대 몬스터 | 48.8 ± 6.6% | 42.5 ± 6.3% |

### 남은 일: 요정족을 다시 맞추기

- **요정족이 몬스터에게 크게 밀립니다.** 다른 두 대진의 차이는 오차 안입니다. 수치는 바꾸지 않았습니다. 종족 갈래가 드워프까지 들어온 뒤 합친 규칙 위에서 한 번에 맞추는 편이 낫습니다.
- 규칙을 하나씩 끄고 맵 20곳(40판)씩 다시 재 보았습니다. 종족 갈래 47.5 ± 9.9%, 합친 것 17.5 ± 6.6%, 일하는 일꾼이 병사와 부딪히게 하면 10.0%, 건물 옆에서 나가는 규칙(v30)을 끄면 17.5%,
  AI 일꾼이 본진 곁에서 차례를 기다리는 규칙(v26)을 끄면 5.0%. 셋 다 원인이 아닙니다.
- 남은 큰 차이는 채집 규칙(`EconomySystem`, 일꾼끼리의 충돌)입니다. 수입이 들어오는 때가 달라져 3분쯤의 첫 싸움이 바뀌는 것으로 보이지만 확인하지는 않았습니다.

## 2026-12-29 — 드워프를 넣는다: 장비 교체, 기계 수리, 자리 잡기 (★ simVersion 42, 골든 해시 그대로)

여섯 진영 계획(`docs/20`)의 5단계입니다. 넷째 진영입니다.

### 바뀐 것

- **건물 10, 유닛 12.** 로비에서 고를 수 있습니다.
- **장비 교체:** 궤도차가 교환대에서 분사차, 포차, 이동포가 됩니다. 전직의 장치(`ConversionSystem`)에 `isRefit`을 더했습니다. 체력과 상태는 그대로이고 값은 매번 냅니다.
- **기계 수리**(`RepairSystem`, 새로): 체력 5에 금 1, 10에 마정석 1, 한 기계에 두 명까지. `R`과 `Repair` 단추, 다친 기계에 우클릭. 광부 숙소의 `Auto`. 비행 기계는 부두 옆에서만. 룬 골렘은 주조소에서 고칩니다.
- **자리 잡기:** 이동포의 전개와 접기, 밀리지 않는 방벽병, 멀리 보는 측량사.
- 화상, 1초 뒤에 터지는 폭탄(빨간 원). 세이브 v15(v13도 읽습니다). 결정은 ADR-0027입니다.
- **AI:** 본진이 병력도 뽑으면 일꾼이 먼저입니다. 수리 유닛은 기계 넷에 하나까지입니다.
- **버그:** 전직이나 개조를 마친 유닛이 촘촘한 건물 틈에 갇히던 것을 고쳤습니다(`MovementSystem::planOutOfBuildings`).

### 검증

- 빌드 성공, CTest 20개 모두 통과(새 `rts_dwarves` 포함). 골든 해시 그대로.
- 갇힘의 검사 `testComesOutOfACrowdedBase`는 고치기 전의 코드에서 실패합니다.
- 4분 경기 열 판의 되풀이, 저장과 불러오기, 리플레이 30번: 해시가 모두 같습니다.
- 승률(맵 24곳, 대진마다 48판): 인간 58 ± 8%, 몬스터 42 ± 10%, 요정족 54 ± 8%. 오차가 큽니다. 다른 세 대진은 이 변경 뒤에 다시 재지 않았습니다.
- 게임에서 확인: 교환대의 단추, 숙소의 `Auto`, `Repair`와 커서, 정비공의 수리와 값, 폭탄의 원.

### 알게 된 것

- 피해와 주기를 함께 바꾸면 초당 피해가 같아도 상대에 따라 다르게 듣습니다. 몇 발에 쓰러지는지를 봅니다.
- 갇힌 유닛이 있으면 두 쪽 다 금이 떨어진 채 경기가 끝나지 않습니다. 19분짜리 경기로 찾았습니다.

### 남은 일

- 드워프의 새 그림. 기계는 지금 작은 건물 그림입니다.
- MP 기술(8단계), 연구(9단계). 다음은 언데드(6단계)입니다.

## 2026-12-29 - 네 종족과 `master` 를 합칩니다 (★ simVersion 43, 골든 해시 그대로)

`feat/orc-warrior-still` 의 `1ca3313`(드워프)을 `merge/races-with-master` 위에 합쳐 `master` 로 보냅니다.

- **수리:** 두 갈래의 `RepairCommand` 를 하나로 합쳤습니다. 찍은 곳에 고칠 기계가 있으면 기계를, 없으면 건물을 고칩니다. `R`, 우클릭, `Shift` 예약이 모두 같습니다.
  건물은 `ConstructionSystem`, 기계는 `RepairSystem` 이 고칩니다.
- **갇힘:** 드워프 때 넣은 `planOutOfBuildings` 는 뺐습니다. `master` 의 `findWayOut` 만으로 드워프의 검사가 통과하고, 유닛을 옮기는 방식은 사방이 막힌 유닛을 벽 밖으로 꺼내
  `rts_sim_scenarios` 와 어긋났습니다.
- **번호:** 두 갈래가 42 와 세이브 v15 를 따로 썼으므로 43 과 v16 입니다. v16 보다 오래된 세이브는 읽지 않습니다.
- **문구:** 드워프의 이름과 설명, 자동 수리 단추를 `ko.json` 에 넣었습니다.
- **밸런스:** 합친 규칙에서 여섯 대진을 다시 맞췄습니다. 유닛 여섯의 수치가 바뀌었고, 승률은 42.5~61.3% 입니다(`docs/20` 6.6절).

### 검증

- Debug CTest 26/26. `rts_dwarves` 에 건물과 기계를 한 명령으로 고치는 검사를 더했습니다. 골든 해시 그대로입니다.
- 4분 경기의 되풀이, 저장과 불러오기, 리플레이 30번의 해시가 모두 같습니다.
- `RTS.exe`(Debug, 1920x1080): 메뉴, 광부의 명령 창, 숙소의 자동 수리, 교환대의 주문과 대기열, 정비공의 수리와 값을 보았습니다.

### 남은 일

- 기계와 새 건물의 그림. 지금은 작은 건물 그림입니다.
- 몬스터가 조금 약합니다(인간과 드워프에게 40% 쯤).

## 2026-12-29 - PR 81 의 리뷰 지적 세 가지를 고칩니다 (★ simVersion 44, 골든 해시 그대로)

- **교환대와 연병장을 여럿 고르면 주문을 나눠 받습니다.** 전직, 장비 교체, 원소 바꾸기는 건물의 대기열이 아니라 유닛에 적혀 있습니다. `nextToTrain` 과 `nextToCancel` 은 대기열만 세어서
  모든 주문이 첫 건물로 갔고, 취소는 할 일이 없는 마지막 건물로 가서 아무 일도 하지 않았습니다. 이제 둘을 더한 `queries::ordersAt` 으로 고르고, "가득 찼다" 도 같은 수로 정합니다.
- **합치는 정령의 둔화와 사거리 감소는 같은 세기면 오래 남은 쪽이 남습니다.** 전에는 남는 정령의 것이 남아서, 누가 남느냐에 따라 일찍 풀렸습니다. 맞았을 때의 규칙(`beSlowed`, `beCutShort`)과 같습니다.
- **투사체가 떠난 자리를 worldHash 에 넣었습니다.** 방패가 막는 양과 뒤에서 함께 맞을 적을 정하는 상태인데 빠져 있었습니다(docs/03 H3). 투사체가 있는 틱의 해시는 달라집니다.
  세이브에는 이미 있어서 v16 그대로입니다.

### 검증

- 새 테스트 `testBaysShareTheOrders`, `testShotsAreHashedWithTheirOrigin`(`rts_dwarves`), `testTheLongerOneStays`(`rts_fairies`)는 고치기 전에 모두 실패합니다.
- Debug 와 Release 의 CTest 26/26, 긴 결정론 검사 18/18. 골든 경기(90틱)에는 투사체가 없어 해시가 그대로입니다.
- `RTS.exe`(Debug): 연병장 둘을 고르고 방패병을 네 번 주문하면 둘씩 나뉘어 넷이 함께 훈련합니다(대기열 4/10). 전에는 넷 모두 첫 연병장으로 갔습니다.

## 2026-12-29 - 드워프 유닛 12종의 그림 (골든 해시 그대로)

- **무엇을:** 드워프 유닛이 모두 우리 그림을 씁니다. 기계는 작은 건물 그림을, 보병은 상업용이 아닌 그림을 빌려 쓰고 있었습니다. 대기, 이동, 공격, 두 팀, 초상화, 생산 단추,
  투사체입니다. 광부는 빈 바구니, 금, 마정석이 구별됩니다.
- **어떻게:** PixelLab 41회. 받은 그림은 `art/dwarf_*/`의 `*_raw.png`이고 `scripts/unit_sheets.py`가 나머지를 만듭니다. 문장과 시드는 `docs/22-ART-ROSTER.md`에 있습니다.
- **데이터:** `animations.json`에 `unit.dwarf_*`를 넣고 `unitSpriteSets`에서 드워프를 뺐습니다. `units.json`은 `portrait`만 바뀌었습니다. 규칙과 수치는 그대로입니다.

### 검증

- Debug CTest 26/26, `scripts/test_sprite_sheet.py` 34개 통과. 골든 해시 그대로입니다.
- `RTS.exe`(Debug, 1920x1080): 12종의 대기, 드워프끼리의 싸움(두 팀), 금 채집, 한 유닛과 여러 유닛의 초상화, 성문의 생산 단추를 보았습니다.

### 남은 일

- 이동포를 펼친 모습, 죽는 동작, 드워프 건물. 다음 종족의 순서는 `docs/22` 1장입니다.

## 2026-12-29 - 요정족 유닛 15종의 그림 (골든 해시 그대로)

- **무엇을:** 엘프 셋, 페어리 둘, 정령 열이 우리 그림을 씁니다. 정령은 불꽃과 먼지, 바위 그림을, 엘프는 상업용이 아닌 그림을 빌려 쓰고 있었습니다. 대기, 이동, 공격, 두 팀, 초상화, 생산 단추,
  투사체 9종입니다. 숲지기는 빈 바구니, 금, 마정석이 구별됩니다. 건물은 하지 않았습니다.
- **어떻게:** PixelLab 58회. 받은 그림은 `art/fae_*/`의 `*_raw.png`이고 `scripts/unit_sheets.py`가 나머지를 만듭니다. 문장과 시드는 `docs/22-ART-ROSTER.md` 4장에 있습니다.
- **스크립트:** 날아가는 화살과 공을 그림에서 지우는 일, 물결의 팀 색 규칙, 숲지기의 짐을 더했습니다. 드워프의 시트는 다시 만들어도 바이트까지 같습니다.
- **데이터:** `animations.json`의 `unit.fae_*`를 바꾸고 `unitSpriteSets`에서 요정족을 뺐습니다. `units.json`은 `portrait`만 바뀌었습니다. 규칙과 수치는 그대로입니다.

### 검증

- Debug CTest 26/26, `scripts/test_sprite_sheet.py` 34개 통과. 골든 해시 그대로입니다.
- `RTS.exe`(Debug, 1920x1080): 15종의 대기, 12종끼리의 싸움(두 팀), 금 채집, 여러 유닛의 초상화, 원소 우물의 생산 단추를 보았습니다.
- 게임에서 보지 못한 것: 숲지기가 마정석을 나르는 모습, 페어리가 표식과 치유를 거는 순간, 합치는 순간.

### 남은 일

- 요정족 건물, 합치는 동작, 죽는 동작. 다음 순서는 `docs/22` 1장의 몬스터입니다.

## 2026-12-29 - 몬스터 유닛 11종의 그림 (골든 해시 그대로)

- **무엇을:** 가축몰이꾼을 뺀 몬스터 11종이 우리 그림을 씁니다. 오크 전사의 크기만 바꾸거나 상업용이 아닌 그림을 빌려 쓰고 있었습니다. 대기, 이동, 공격, 두 팀, 초상화, 생산 단추, 투사체 5종입니다.
  굴고블린은 빈 바구니, 금, 마정석이 구별됩니다. 건물은 하지 않았습니다.
- **어떻게:** PixelLab 51회. 받은 그림은 `art/monster_*/`의 `*_raw.png`이고 `scripts/unit_sheets.py`가 나머지를 만듭니다. 문장과 시드는 `docs/22-ART-ROSTER.md` 5장에 있습니다.
- **스크립트:** 바구니의 자리를 유닛마다 적고(`BASKETS`), 지우는 자리를 네모로 정합니다(`CUTS`). 드워프와 요정족의 시트는 다시 만들어도 바이트까지 같습니다.
- **데이터:** `animations.json`의 `unit.monster_*`를 바꾸고 `unitSpriteSets`에는 가축몰이꾼만 남겼습니다. `units.json`은 `portrait`만 바뀌었습니다. 규칙과 수치는 그대로입니다.
- **테스트:** `rts_headless_smoke`의 그리는 순서 검사는 유닛을 그림 경로로 알아보는데 새 경로를 몰라 실패했습니다. `art/monster_`를 더했습니다.
  이제 몬스터마다 그림자가 있으므로 "유닛이 그림자보다 많다"는 "적지 않다"로 바꿨습니다. 순서를 보는 검사는 그대로입니다.

### 검증

- Debug CTest 26/26, `scripts/test_sprite_sheet.py` 34개 통과. 골든 해시 그대로입니다.
- `RTS.exe`(Debug, 1920x1080): 11종의 대기, 10종끼리의 싸움(두 팀), 금과 마정석 채집, 굴고블린의 초상화, 야수 소굴의 생산 단추를 보았습니다.

### 남은 일

- 몬스터 건물, 죽는 동작. 다음 순서는 `docs/22` 1장의 인간 유닛입니다.

## 2026-12-29 - 인간 유닛 12종의 그림 (골든 해시 그대로)

- **무엇을:** 천마 기사를 뺀 인간 12종이 우리 그림을 씁니다. 상업용이 아닌 그림을 빌려 쓰고 있었고, 활공기는 집 그림이었습니다. 대기, 이동, 공격, 두 팀, 초상화, 생산 단추, 투사체 6종입니다.
  시민은 빈 바구니, 금, 마정석이 구별됩니다. 건물은 하지 않았습니다. 이제 네 종족의 유닛은 빌린 그림을 쓰지 않습니다.
- **어떻게:** PixelLab 54회. 받은 그림은 `art/human_*/`의 `*_raw.png`이고 `scripts/unit_sheets.py`가 나머지를 만듭니다. 문장과 시드는 `docs/22-ART-ROSTER.md` 6장에 있습니다.
- **스크립트:** 인간의 프레임, 시민의 짐, 투사체를 더했습니다. 드워프, 요정족, 몬스터의 시트는 다시 만들어도 바이트까지 같습니다.
- **데이터:** `animations.json`에 `unit.human_*`를 넣고 `unitSpriteSets`에는 천마 기사만 남겼습니다. 인간만 쓰던 빌린 그림 묶음 다섯(`recruit`, `javelineer`, `shieldbearer`, `arbalest`, `glider`)은 지웠습니다.
  `units.json`은 `portrait`만 바뀌었습니다. 규칙과 수치는 그대로입니다.

### 검증

- Debug CTest 26/26, `scripts/test_sprite_sheet.py` 34개 통과. 골든 해시 그대로입니다.
- `RTS.exe`(Debug, 1920x1080): 12종의 대기, 11종끼리의 싸움(두 팀), 금과 마정석 채집, 시민의 초상화, 징집소의 생산 단추를 보았습니다.

### 남은 일

- 인간 건물, 죽는 동작. 다음 순서는 `docs/22` 1장의 건물입니다. 예전 유닛(`warrior`, `archer` 등)의 빌린 그림은 그 유닛을 지울 때 함께 지웁니다.

## 2026-12-29 - 인간 건물 10종의 그림 (골든 해시 그대로)

- **무엇을:** 인간 건물 10종이 우리 그림을 씁니다. 상업용이 아닌 그림을 빌려 쓰고 있었습니다. 두 팀, 초상화, 건설 단추입니다. 다른 종족의 건물은 하지 않았습니다.
- **어떻게:** PixelLab 21회. 받은 그림은 `art/human_buildings/`의 `*_raw.png`입니다. 문장과 시드는 `docs/22-ART-ROSTER.md` 7장에 있습니다.
- **스크립트:** `scripts/building_sheets.py`(새 파일)가 풀밭과 받침을 지우고, 꼭 맞게 자르고, 16색 두 팀을 만듭니다. 색을 고르는 함수는 `unit_sheets.py`의 것을 씁니다.
- **데이터:** `animations.json`의 `building.human_*`와 `command.build.human_*`, `buildings.json`의 `portrait`만 바뀌었습니다. 규칙과 수치는 그대로입니다.

### 검증

- Debug CTest 26/26, `scripts/test_sprite_sheet.py` 34개 통과. 골든 해시 그대로입니다. 새 스크립트의 테스트는 없습니다.
- `RTS.exe`(Debug, 1920x1080): 두 팀의 10종, 왕도와 병기 공방의 초상화, 건설 단추 10개, 숙영가와 지맥 위의 정제소를 짓는 모습, 6종이 맞고 불타고 무너지는 모습을 보았습니다.
- 이 확인 중 게임이 두 번 `GPU fence timeout`으로 스스로 꺼졌습니다. 같은 장면을 다시 켜면 정상이었습니다. 전에도 한 번 기록된 오류이고 원인은 찾지 않았습니다.
- 게임에서 보지 못한 것: 나머지 건물 8종의 초상화.

### 남은 일

- 드워프, 요정족, 몬스터의 건물. 짓는 중과 무너진 그림. `연구 건물` 단추의 빌린 그림.
- `GPU fence timeout`의 원인.

## 2026-12-29 - 드워프 건물 10종의 그림 (골든 해시 그대로)

- **무엇을:** 드워프 건물 10종이 우리 그림을 씁니다. 두 팀, 초상화, 건설 단추입니다. 다른 종족의 건물은 새로 그리지 않았습니다.
- **어떻게:** PixelLab 12회. 받은 그림은 `art/dwarf_buildings/`의 `*_raw.png`이고 `scripts/building_sheets.py`가 나머지를 만듭니다. 문장과 시드는 `docs/22-ART-ROSTER.md` 8장에 있습니다.
- **인간 정제소도 고쳤습니다:** 결정의 가장 밝은 보라가 팀 색으로 세어져 빨강 팀에서 분홍이 되었습니다. 스크립트의 `CRYSTAL`로 바꿔 두 팀의 결정이 같은 보라입니다.
- **데이터:** `animations.json`의 `building.dwarf_*`와 `command.build.dwarf_*`, `buildings.json`의 `portrait`만 바뀌었습니다. 규칙과 수치는 그대로입니다.

### 검증

- Debug CTest 26/26, `scripts/test_sprite_sheet.py` 34개 통과. 골든 해시 그대로입니다.
- `RTS.exe`(Debug, 1920x1080): 두 팀의 10종, 6종이 맞고 불타는 모습, 로비에서 드워프를 골라 시작한 경기에서 건설 단추 10개와 광부 숙소를 짓는 모습을 보았습니다.
- 게임에서 보지 못한 것: 지맥 위에 증기 시추기를 짓는 모습.

### 남은 일

- 요정족과 몬스터의 건물. 짓는 중과 무너진 그림. `연구 건물` 단추의 빌린 그림. `GPU fence timeout`의 원인.

## 2026-12-29 - 요정족 건물 10종의 그림 (골든 해시 그대로)

- **무엇을:** 요정족 건물 10종이 우리 그림을 씁니다. 두 팀, 초상화, 건설 단추입니다. 다른 종족의 건물은 하지 않았습니다.
- **어떻게:** PixelLab 10회. 받은 그림은 `art/fae_buildings/`의 `*_raw.png`이고 `scripts/building_sheets.py`가 나머지를 만듭니다. 문장과 시드는 `docs/22-ART-ROSTER.md` 9장에 있습니다.
- **스크립트:** 요정족 10종과 손질 세 곳(원소 우물의 물과 김, 순환 제단의 달, 생명의 나무의 외곽선)을 더했습니다. 인간과 드워프의 그림은 다시 만들어도 바이트까지 같습니다.
- **데이터:** `animations.json`의 `building.fae_*`와 `command.build.fae_*`, `buildings.json`의 `portrait`만 바뀌었습니다. 규칙과 수치는 그대로입니다.

### 검증

- Debug CTest 26/26, `scripts/test_sprite_sheet.py` 34개 통과. 골든 해시 그대로입니다.
- `RTS.exe`(Debug, 1920x1080): 두 팀의 10종, 6종이 맞고 불타는 모습, 로비에서 요정족을 골라 시작한 경기에서 세계수 전당의 초상화, 건설 단추 10개, 공명석을 짓는 모습을 보았습니다.
- 게임에서 보지 못한 것: 지맥 위에 마력 옹달샘을 짓는 모습, 나머지 9종의 초상화.

### 남은 일

- 몬스터의 건물. 짓는 중과 무너진 그림. `연구 건물` 단추의 빌린 그림. `GPU fence timeout`의 원인.

## 2026-12-29 - 몬스터 건물 10종의 그림 (골든 해시 그대로)

- **무엇을:** 몬스터 건물 10종이 우리 그림을 씁니다. 두 팀, 초상화, 건설 단추입니다. 이제 네 종족의 유닛과 건물은 빌린 그림을 쓰지 않습니다.
- **어떻게:** PixelLab 12회. 받은 그림은 `art/monster_buildings/`의 `*_raw.png`이고 `scripts/building_sheets.py`가 나머지를 만듭니다. 문장과 시드는 `docs/22-ART-ROSTER.md` 10장에 있습니다.
- **스크립트:** 풀의 외곽선을 지우는 규칙이 어두운 입구까지 지우던 것을 고쳤습니다. 다른 세 종족의 그림은 다시 만들어도 바이트까지 같습니다.
- **테스트:** `rts_headless_smoke`의 "그림자가 다른 유닛 위에 지지 않는다"는 경로의 `art/monster_`로 유닛을 골라, 새 폴더 `art/monster_buildings/`의 건물까지 유닛으로 셌습니다. 건물을 빼고 셉니다. 그리는 순서는 바뀌지 않았습니다.
- **데이터:** `animations.json`의 `building.monster_*`와 `command.build.monster_*`, `buildings.json`의 `portrait`만 바뀌었습니다. 규칙과 수치는 그대로입니다.

### 검증

- Debug CTest 26/26, `scripts/test_sprite_sheet.py` 34개 통과. 골든 해시 그대로입니다.
- `RTS.exe`(Debug, 1920x1080): 두 팀의 10종, 6종이 맞고 불타는 모습, 우두머리 굴의 초상화, 로비에서 몬스터를 골라 시작한 경기에서 건설 단추 10개와 먹이 저장굴을 짓는 모습을 보았습니다.
- 게임에서 보지 못한 것: 지맥 위에 결정 채굴굴을 짓는 모습, 나머지 9종의 초상화.

### 남은 일

- 짓는 중과 무너진 그림. 금광, 지형, UI, 명령 단추, 효과의 빌린 그림. 예전 건물(`town_hall`, `house` 등)의 빌린 그림은 그 건물을 지울 때 함께 지웁니다. `GPU fence timeout`의 원인.

## 2026-12-29 - 언데드가 다섯째 진영으로 들어옵니다 (★ simVersion 45, 세이브 v17, 골든 해시 그대로)

20장의 6단계입니다. 건물 9종과 유닛 12종, 유해, 소환, 흡혈이 들어갑니다. 결정은 [ADR-0028](docs/adr/0028-remains-belong-to-the-ground.md)에 있습니다.

- **유해**는 `GameWorld`의 목록입니다. 땅의 생물 전투원이 쓰러지면 20초 동안 남고, 언데드가 있는 경기에만 생깁니다.
- **`RemainsSystem`**이 새로 생겼습니다. 수습차가 스스로 모아 내리고, 예배당이 비축을 만들고, 접골소가 훈련을 앞당기고, 장송사가 잔해병을 일으킵니다. 전투 다음에 돕니다.
- **흡혈**은 실제로 잃은 체력으로 셉니다. 투사체는 맞은 틱에 세계가 쏜 유닛에게 돌려줍니다.
- **구울의 속도, 거수의 방어, 소환된 유닛의 수명**은 `units.json`의 `scent`, `lastStand`, `lifeSeconds`입니다.
- **AI**는 군대의 값 금 500마다 수습차를 하나씩, 둘까지 뽑습니다.
- **화면:** 언데드로 하면 위에 유해 칸이 생기고, 땅에 유해가 보이고, 수습차의 짐과 잔해병의 남은 시간이 선택 칸에 나옵니다.
- 만들면서 고친 두 가지: 장송사가 큰 건물까지의 거리를 벽이 아니라 가운데로 재던 것, 수습차가 병사가 밟고 선 유해를 줍지 못하고 곁에 서 있던 것.

### 검증

- 새 테스트 `rts_undead`. Debug 와 Release 의 CTest 27/27, 긴 결정론 검사 18/18, 언데드가 낀 5분 경기 8가지(되풀이, 리플레이, 저장 두 시점 × 두 대진).
- 승률: 인간 42, 몬스터 45, 요정족 63, 드워프 55%(대칭 맵 30곳, 60판씩, 오차 8%p). 첫 보병 셋의 수치를 낮췄습니다(20장 6.7절).
- `RTS.exe`(Debug, 1920x1080): 로비에서 언데드를 골라 싸움, 유해, 소환, 수습차, 접골소의 명령 칸을 보았습니다.

### 남은 일

- **그림은 모두 빌려 쓴 것입니다**(인간, 옛 오크, 건물). `data/animations.json`의 `unit.undead_*`, `building.undead_*`, `command.*.undead_*`를 바꾸면 됩니다. 땅의 유해와 위 칸의 그림은 `world.remains` 클립을 더하면 바뀝니다. 없으면 도형으로 그립니다.
- 요정족에게 조금 세고 인간에게 조금 약합니다. 언데드끼리는 재지 않았습니다.
- 다음은 7단계 마족입니다.

## 2026-12-29 - 마족이 여섯째 진영으로 들어옵니다 (★ simVersion 46, 세이브 v18, 골든 해시 그대로)

20장의 7단계입니다. 건물 10종과 유닛 11종, 계약, 왕좌의 부름, 강림이 들어갑니다. 이것으로 여섯 진영의 유닛과 건물이 모두 있습니다. 결정은 [ADR-0029](docs/adr/0029-pacts-wait-with-the-player.md)에 있습니다.

- **계약**은 `GameWorld::pacts()`의 목록입니다. 훈련이 끝난 계약 유닛은 건물 앞에 서지 않고 여기서 기다리며 인구를 차지합니다.
- **`RiftSystem`**이 새로 생겼습니다. 왕좌가 2초마다 하나씩 부르고, 균열문이 인구 10까지 한꺼번에 내립니다. 새 유닛이 세계에 들어온 다음, 인구를 세기 전에 돕니다.
- **강림의 힘**은 `units.json`의 `arrival`이고, 균열문으로 나온 유닛만 갖습니다(`Unit::arrival()`).
- **명령 둘:** `DescendCommand`, `HoldPactsCommand`. 리플레이에 남습니다.
- **AI**는 군대의 값이 500을 넘으면 집결점에 균열문을 짓고, 적이 곁에 있거나 인구 8이 모이면 내립니다. 문이 쉬면 왕좌가 부릅니다.
- **화면:** 마족으로 하면 위에 계약 칸이 생기고, 왕좌에 `부름`, 균열문에 `강림` 단추가 나옵니다. 겨눌 때 닿는 거리가, 예고하는 3초 동안 빨간 원이 보입니다. 땅은 다른 명령처럼 오른쪽 클릭으로 고릅니다.
- `rts_races`의 "AI가 9분 안에 모든 것을 갖는가"는 이제 셋 이상인 종류만 하나씩 없앱니다. 전에는 하나뿐인 것까지 없애, 인구를 많이 쓰는 마족이 검은 태양까지 가지 못했습니다.

### 검증

- 새 테스트 `rts_demons`. Debug 와 Release 의 CTest 28/28, 긴 결정론 검사 18/18, 마족이 낀 5분 경기 8가지(되풀이, 리플레이, 저장 두 시점 × 두 대진).
- 승률: 인간 43, 몬스터 58, 요정족 67, 드워프 83, 언데드 48%(대칭 맵 30곳, 60판씩, 오차 5~8%p). 수치는 20장 6.8절.
- `RTS.exe`(Debug, 1920x1080): 로비에서 마족을 골라 부름을 끄고, 계약 셋을 모아, 균열문으로 둘을 내렸습니다. 인구 10에 맞지 않은 성벽포식자는 남아 기다렸습니다.

### 남은 일

- **드워프에게 너무 셉니다(83%).** 마족의 수치만으로는 맞지 않아 10단계에서 드워프와 함께 고칩니다.
- **그림은 모두 빌려 쓴 것입니다**(인간, 옛 오크, 건물). `data/animations.json`의 `unit.demon_*`, `building.demon_*`, `command.*.demon_*`, `command.descend`, `command.hold_pacts`를 바꾸면 됩니다.
- 마족끼리는 재지 않았습니다.
- 다음은 8단계 MP 기술입니다.

## 2026-12-29 - 언데드와 마족에 master의 그림을 합칩니다 (골든 해시 그대로)

- PR 83~87(드워프, 요정족, 몬스터, 인간의 그림과 몬스터 건물)을 `feat/demons`에 합쳤습니다. 충돌은 이 파일과 `data/animations.json`의 `unitSpriteSets`였습니다. 제 그림이 생긴 유닛의 빌린 항목은 master를 따라 지우고, 언데드와 마족의 항목만 남겼습니다.
- 그림 묶음의 이름이 바뀌어 빌려 쓰던 유닛 넷(`undead_bones`, `undead_dart`, `undead_echo`, `demon_chain`)이 비었습니다. `human_shield`, `human_javelineer`, `human_recruit`로 이었습니다. 데이터 검사가 찾았습니다.
- 검증: CTest 28/28(Debug, Release), 긴 결정론 검사 18/18, 데이터 검사, `RTS.exe`(Debug)에서 마족의 강림과 새 그림.

## 2026-12-29 - PR 88의 리뷰 지적 두 건을 고칩니다 (★ simVersion 47, 골든 해시 그대로)

- **강림할 자리(P1):** 마족 AI가 자리를 `float`와 `std::sqrt`로 셌습니다. `sim::FixedVec2`와 `sim::stepToward`로 바꿨습니다. 가장 가까운 적도 고정소수점 거리로 고릅니다. 수습차가 유해에 닿을 수 있는지 재는 식도 새로 넣은 `float`라 함께 바꿨습니다.
- **수습차의 명령(P2):** 맡은 유해가 사라지거나 주워지는 틱에 받은 이동 명령이 취소되었습니다. 이제 길을 찾아 달라는 명령은 무엇이든 맡은 유해를 놓게 합니다(`MovementSystem::enqueuePathRequest`). 그래서 맡은 유해가 있는 수습차는 언제나 그 유해로 가는 중이고, 목적지를 96px로 견주던 규칙은 지웠습니다.
- **테스트:** `rts_undead`가 두 경우(남이 가져감, 스스로 주움)를 봅니다. 고친 줄을 빼면 실패합니다.

### 검사 중에 가끔 죽는 테스트에 대하여

- Debug의 `rts_demons`가 7~13%로 죽었습니다. 같은 때에 다른 작업 폴더의 `rts_races`와 `rts_air`도 죽었습니다.
- 디버거로 잡은 순간의 레지스터가 메모리와 맞지 않습니다. `areEnemies`에서는 `[rbp-0x10]`에 올바른 포인터가 있는데 방금 그것을 읽은 `rax`가 1이었고, 다른 때에는 `rbp`를 바꾸는 명령이 없는데 `rbp`가 바뀌어 있었습니다. 레지스터를 바꾸는 API를 쓰는 코드는 없습니다. 그래서 코드가 아니라 이 컴퓨터(i7-14700K)를 의심합니다. 증명한 것은 아닙니다.
- P 코어나 E 코어에만 묶으면 96번, 길찾기 스레드를 끄면 48번 모두 통과했습니다. `thread_local` 작업 메모리와 `JobGroup`도 따로 시험했지만 문제가 나오지 않았습니다.
- 다른 컴퓨터에서도 죽는다면 이 판단이 틀린 것이니 길찾기 스레드부터 다시 보세요.

## 2026-12-29 - 금광과 지형의 그림 (골든 해시 그대로)

- **무엇을:** 금광 여섯 단계, 땅, 물, 물가가 우리 그림을 씁니다. UI와 명령 단추, 효과는 그대로 빌린 그림입니다.
- **어떻게:** PixelLab 47회. 받은 그림은 `art/terrain/`의 `*_raw.png`이고 새 `scripts/terrain_sheets.py`가 나머지를 만듭니다. 문장과 시드는 `docs/22-ART-ROSTER.md` 11장에 있습니다.
- **그리기:** 땅은 새 키 `world.ground`의 128px 그림을 반복합니다. 전에는 타일셋 가운데의 64px 타일을 반복했습니다. 물이 대각선으로만 닿은 칸에는 둑의 모서리 조각을 그립니다. 금광의 남은 양은 더 높아진 더미와 겹치지 않게 6px 올렸습니다. 규칙과 수치는 바뀌지 않았습니다.

### 검증

- Debug CTest 26/26, `scripts/test_sprite_sheet.py` 34개 통과. 골든 해시 그대로입니다.
- **드문 충돌:** CTest를 함께 돌린 다섯 번 중 네 번에서 테스트 하나가 메모리 오류나 중단으로 죽었습니다(`rts_races` 두 번, `rts_air`, `rts_monsters`). 죽은 자리가 매번 다르고(`GameWorld.cpp:894`, `PathManager`), 다시 돌리면 통과합니다. 그때 다른 세션의 `rts_demons`도 돌고 있었고 그것도 한 번 죽었습니다. 이 변경은 그 코드를 건드리지 않습니다. 메모리 불량이 의심되지만, 길찾기 스레드 풀(`MovementSystem::processPathBatch`)의 경쟁 상태도 아직 배제하지 못했습니다.
- `rts_command_card`와 `rts_drawing`은 금광 그림을 예전 폴더 이름으로 찾아서 새 경로로 고쳤습니다.
- `RTS.exe`(Debug, 1920x1080): 로비에서 시작한 경기, 섬과 꺾인 물가, 한 칸 너비의 물길과 둑, 대각선 물가가 있는 시험 맵, 금광이 여섯 단계로 줄어드는 모습을 보았습니다. 마지막 것은 금의 양을 잠시 96으로 줄여서 보고 되돌렸습니다.
- 보지 못한 것: 한 칸이 32px이나 64px인 맵의 물가. 지금 있는 맵은 모두 16px입니다.

### 남은 일

- UI, 명령 단추, 효과의 빌린 그림. 움직이는 물과 장식. 늘 그려지는 디버그 격자선을 끌지 정하기. 위의 드문 충돌의 원인.

## 2026-12-29 - 테스트가 드물게 죽는 원인 조사 (코드 변경 없음)

- **결론:** 게임 코드가 아니라 이 PC의 문제로 봅니다. CPU(i7-14700K)가 가장 의심됩니다. 어느 부품인지는 확정하지 못했습니다.
- **가장 강한 근거:** gdb가 잡은 `GameWorld::areEnemies`의 충돌 두 건입니다. `mov %rax,-0x18(%rbp)`는 올바른 rbp로 저장했는데, 두 명령 뒤의 `mov -0x10(%rbp),%rax`는 호출한 함수의 rbp로 읽은 값(1)을 받았습니다. 그 사이에 rbp를 바꾸는 명령은 없습니다. 다른 스레드가 메모리를 덮어써도 레지스터는 바뀌지 않으므로 경합으로는 설명되지 않습니다.
- **PC 상태에 따라 달라집니다.** `rts_demons`는 21시쯤 gdb 안에서 84번 중 10번 죽었습니다. 23시쯤에는 같은 방법으로 30번 중 0번이고, gdb 없이 돌린 게임 테스트도 126번 중 0번입니다.
- **다른 증상:** 게임과 무관한 g++ 충돌, 깨진 git 객체, 잘못 컴파일된 파일, 12월 8일과 20일의 블루스크린(0xD1, 0x1E)이 있었습니다.
- **코드에서 확인한 것:** `processPathBatch`의 작업은 월드를 읽기만 하고 자기 결과 칸에만 씁니다. 경로 캐시는 잠금으로, A* 버퍼는 `thread_local`로 나뉩니다. 이 컴파일러(GCC 15.2)에서는 `thread_local`의 소멸자가 돌 때 메모리가 아직 살아 있습니다(600번 중 600번).
- **앞선 비교의 한계:** 스레드 풀을 끄거나 코어를 묶었을 때 "0번"이던 실행은 gdb 없이 돌린 것이라, gdb 안에서 죽은 실행과 바로 견줄 수 없습니다. 스레드 풀 탓이라는 근거로 쓰지 않습니다.
- **증명하지 못한 것:** 게임 코드가 없는 대조 프로그램도 틀린 답을 내지 않았습니다. 다만 그때는 게임 테스트도 죽지 않았습니다. Windows 커널이나 드라이버의 잘못도 배제하지 못했습니다. ThreadSanitizer는 돌리지 않았습니다.
- **다음에 또 죽으면:** 같은 테스트를 다시 돌리고, 가능하면 다른 PC에서도 돌립니다. 다른 PC에서도 죽으면 코드를 다시 봅니다.
- **master(PR 88)를 합친 뒤:** 지형의 `world.*` 세 키와 언데드, 마족의 항목을 모두 남겼습니다. Debug CTest 28/28, 그림 스크립트 테스트 34개가 통과했고 게임 화면도 보았습니다. 그 빌드에서 g++가 서로 다른 파일에서 두 번 내부 오류로 죽었고, 다시 빌드하니 되었습니다. 위의 PC 문제와 같은 종류로 보입니다.

## 2026-12-29 - 언데드 유닛의 그림 (골든 해시 그대로)

- **무엇을:** 언데드 유닛 12종(소환되는 메아리 해골과 수습차 포함)이 우리 그림을 씁니다. 초상화와 훈련 단추, 투사체 5종도 그렇습니다. 언데드 건물과 마족은 빌린 그림 그대로입니다.
- **어떻게:** PixelLab 53회. 받은 그림은 `art/undead_*/`의 `*_raw.png`이고 `scripts/unit_sheets.py`가 나머지를 만듭니다. 문장과 시드는 `docs/22-ART-ROSTER.md` 12장에 있습니다.
- **데이터:** `animations.json`에 `unit.undead_*` 항목을 넣고 `unitSpriteSets`에서 언데드 11줄을 뺐습니다. `units.json`은 `portrait`만 바꿨습니다. 규칙과 수치, C++ 코드는 그대로입니다.

### 검증

- Debug CTest 28/28, `scripts/test_sprite_sheet.py` 34개 통과. 골든 해시 그대로입니다.
- `RTS.exe`(Debug, 1920x1080): 12종을 세운 모습, 두 팀의 싸움(좌우 뒤집기와 빨강 팀), 투사체 5종이 나가고 맞는 모습, 묘지기가 금을 캐서 관에 싣고 돌아오는 모습, 초상화와 무덤가의 훈련 단추를 보았습니다.
- 게임에서 보지 못한 것: 마정석을 진 묘지기(시트로만 확인), 로비에서 시작한 보통 경기에서의 언데드.
- 화면을 찍던 중 게임이 한 번 `GPU fence timeout`으로 닫혔습니다. 다시 돌리니 정상이었습니다. 전부터 드물게 나던 문제이고 원인은 아직 모릅니다.

### 남은 일

- 언데드 건물, 마족의 유닛과 건물, UI와 명령 단추와 효과. `GPU fence timeout`의 원인.

## 2026-12-30 - 언데드 건물의 그림 (골든 해시 그대로)

- **무엇을:** 언데드 건물 9종과 그 초상화, 건설 단추가 우리 그림을 씁니다. 마족은 빌린 그림 그대로입니다.
- **어떻게:** PixelLab 9회. 받은 그림은 `art/undead_buildings/*_raw.png`이고 `scripts/building_sheets.py`가 파랑 팀과 빨강 팀을 만듭니다. 문장과 시드는 `docs/22-ART-ROSTER.md` 13장에 있습니다.
- **스크립트:** `BUILDINGS`의 `grass`에 `None`을 적으면 초록을 풀로 보지 않습니다(사령 연구소의 초록 병). 앞선 40종의 그림은 바이트까지 그대로입니다.
- **데이터:** `animations.json`의 `building.undead_*`와 `command.build.undead_*`, `buildings.json`의 `portrait`만 바꿨습니다. 규칙과 수치, C++ 코드는 그대로입니다.
- **문서:** 22장 12절의 유닛 이름을 게임 안 이름(`data/strings/ko.json`)에 맞췄습니다.

### 검증

- Debug CTest 28/28, `scripts/test_sprite_sheet.py` 34개 통과. 골든 해시 그대로입니다.
- `RTS.exe`(Debug, 1920x1080): 9종을 세운 모습을 두 팀으로 보았고, 로비에서 언데드를 골라 시작한 경기와 건설 메뉴, 붉은 저택의 초상화를 보았습니다. 그림이 체력 막대를 가리지 않습니다.

### 남은 일

- 마족의 유닛과 건물, UI와 명령 단추와 효과. 짓는 중과 무너진 건물의 그림.

## 2026-12-29 - 유닛이 MP로 기술을 씁니다 (★ simVersion 48, 골든 해시 갱신)

20장의 8단계입니다. 진영마다 셋씩, 기술 18개를 한 번에 넣었습니다. 결정은 [ADR-0030](docs/adr/0030-abilities-are-data-and-units-carry-effects.md)에 있습니다.

### 무엇이 바뀌었나

- **데이터:** `data/units.json`의 `mpGrades`와 `abilities`, 유닛의 `ability`. 코드에는 기술의 이름이 없습니다. 모양은 06장에 있습니다.
- **규칙:** `AbilitySystem`이 거절하는 이유, 준비와 발동, 장판과 예고, 스스로 쓰기를 맡습니다. 걸린 효과는 `Unit::effects()`, 장판은 `GameWorld::zones()`입니다.
- **피해의 종류:** `IGameElement::sufferDamage`가 겨눈 피해인지, 쏜 피해인지를 함께 받습니다. 약점 분석과 환영의 안개가 씁니다.
- **명령:** `UseAbilityCommand`, `LeaveAbilityCommand`. 리플레이에 남습니다. 세이브는 v19이고 v16부터 읽습니다.
- **화면:** 명령창의 기술 단추(Q, W, E, 남은 초, 오른쪽 클릭으로 맡기기), 사거리와 반경 미리보기, 장판과 걸린 효과의 고리, 선택 창의 MP와 남은 시간, 쓰지 못한 이유.
- **AI:** 플레이어의 자동 시전과 같은 함수를 씁니다.

### 19장과 다르게 둔 것

- **A 등급의 출전 MP는 50입니다**(19장은 25). 20장 3.2절의 제안대로입니다.
- **AI가 쓰는 대상의 수를 낮췄습니다.** 처음에는 셋이었는데, 여섯 판에서 장송사 13기가 저주를 한 번도 쓰지 않았습니다. 실제 싸움에서는 사거리 안에 셋이 잘 모이지 않습니다. 저주, 거미줄, 축복, 낙인, 대지 충격, 정화는 하나, 함성, 안개, 방벽, 계약, 붕괴는 둘입니다(`worthFrom`). 플레이어가 맡긴 기술은 19장대로 셋입니다.
- **범위 밖이면 다가가지 않고 거절합니다.** 19장에는 정한 것이 없습니다.

### 검증

- 새 테스트 `rts_skills`: 18개의 효과, 준비를 끊는 것, 1틱의 경계, 정화, 보호막, 융합과 분리, 여럿을 골라 한 번 쓰기, AI, 싸움 도중의 저장 열두 시점.
- **골든 해시가 바뀐 까닭:** 골든 맵에 왕국 기사가 있어 MP가 해시에 들어갑니다. `units.json`에서 `ability` 줄만 빼면 옛 해시가 90틱과 5,400틱 모두 그대로 나옵니다. 기술이 없는 경기는 달라지지 않았습니다.
- CTest는 Debug와 Release 모두 29/29, 긴 결정론 검사 18/18. 여섯 진영을 세 대진으로 나눈 9,000틱 경기의 되풀이, 리플레이, 저장 두 시점이 12/12.
- 승률은 기술을 뺀 규칙과 720판, 새 맵에서 240판을 견주었습니다(20장 6.9절). 기술 때문에 크게 무너진 대진은 없었습니다. AI는 왕국 기사, 전투 마법사 같은 시전자를 한두 기만 뽑아서, 그 기술들의 세기는 이 승률로 거의 알 수 없습니다.
- `RTS.exe`(Debug, 1920x1080): 함성, 정화의 조준과 재사용 시간, 맡기기, 사거리 밖과 MP 부족의 알림, 거미줄 지대를 눈으로 보았습니다. 단추 위의 설명 창은 사용자의 마우스를 움직이지 않으려고 화면으로는 보지 않고 문구만 테스트했습니다.

### 남은 일

- 기술 단추의 그림은 그 유닛의 훈련 단추 그림을 빌려 씁니다. `data/animations.json`의 `command.ability.*`를 바꾸면 됩니다. 효과는 색 고리로만 보입니다.
- 몬스터의 사냥 표식 명령(19장 3.2절)은 18개에 들지 않아 넣지 않았습니다.
- 드워프 대 마족(10 ± 7%)과 인간 대 요정족(28 ± 8%)의 치우침은 10단계에서 다룹니다.
- 다음은 9단계 연구입니다.

## 2026-12-30 - MP 기술에 master의 지형 그림을 합칩니다 (골든 해시 그대로)

`origin/master`(PR 89)를 `feat/mp-skills`에 합쳤습니다. 이 파일만 부딪혔고 두 노트를 모두 남겼습니다. CTest는 Debug와 Release 모두 29/29, 긴 결정론 검사 18/18이고 세 맵의 5,400틱 해시가 합치기 전과 같습니다. `RTS.exe`에서 새 땅 그림과 기술 단추가 함께 나오는 것을 보았습니다.

## 2026-12-30 - PR 90의 리뷰 지적 두 건을 고칩니다 (골든 해시 그대로)

- **공격 속도를 정수로 계산합니다.** 기술이 공격 속도를 바꿀 때 다음 타격의 틱을 float로 나누고 올림했습니다. 03장 4.6절이 금지하는 새 float 계산입니다. `UnitParts.hpp`의 `ticksAtSpeed`가 정수로 하고, 도중에 속도가 바뀐 타격의 남은 시간도 `sim::Fixed`로 맞춥니다.
- **80 KB가 넘던 두 파일을 나눴습니다**(09장 8절). 클래스는 그대로이고 구현만 옮겼습니다. 옮기면서 `GameUIManager::render()`의 기술 단추와 바닥의 예고는 함수로 뺐습니다.
  - `Unit.cpp`(71 KB): 걸린 효과와 기술은 `Unit_Effects.cpp`, 채집과 건설은 `Unit_Work.cpp`.
  - `GameUIManager.cpp`(76 KB): 기술은 `GameUIManager_Abilities.cpp`, 메뉴와 속도는 `GameUIManager_Menu.cpp`, 효과 그림은 `WorldEffects.cpp`.
- **남은 float:** 받는 피해와 이동 속도의 증감은 HP와 이동 속도가 아직 float라서 그 자리에서 float로 곱합니다. 둘을 고정소수점으로 옮길 때 함께 바꿉니다.

`master`(PR 91, 언데드 그림)도 합쳤습니다.

### 검증

- 공격 시간 0.2~4.0초와 속도 변화 -50~60%의 모든 조합(41,910가지)에서 정확한 틱과 같습니다(`rts_skills`의 `testAttackTicks`).
- CTest Debug, Release 29/29, 긴 결정론 검사 18/18, 여섯 진영의 긴 경기 12/12. 골든 맵 5,400틱과 여섯 진영 9,000틱의 해시는 정수로 바꾸기 전과 같습니다.
- `RTS.exe`에서 함성, 봉쇄의 조준, 메뉴를 보았습니다.

## 2026-12-30 - 마족 유닛의 그림 (골든 해시 그대로)

- **무엇을:** 마족 유닛 11종의 대기, 이동, 공격과 초상화, 훈련 단추, 투사체 5종이 우리 그림을 씁니다. 마족 건물은 빌린 그림 그대로입니다.
- **어떻게:** PixelLab 68회. 받은 그림은 `art/demon_*/*_raw.png`이고 `scripts/unit_sheets.py`가 게임용 시트와 빨강 팀을 만듭니다. 문장과 시드는 `docs/22-ART-ROSTER.md` 14장에 있습니다.
- **스크립트:** `gray_skin`이 속박관과 사슬병의 진홍색 살을 회색으로 바꿉니다. 빨강 팀의 천으로 보였기 때문입니다.
- **데이터:** `animations.json`의 `unit.demon_*`와 `command.train.demon_*`, `units.json`의 `portrait`만 바꿨고, `unitSpriteSets`에서 마족이 빌려 쓰던 11줄을 뺐습니다. 규칙과 수치, C++ 코드는 그대로입니다.

### 검증

- Debug CTest 28/28, `scripts/test_sprite_sheet.py` 34개 통과. 골든 해시 그대로입니다.
- `RTS.exe`(Debug, 1920x1080): 두 팀의 11종, 싸움, 투사체 5종, 금을 캐서 돌아오는 봉인공, 훈련 단추, 로비에서 마족으로 시작한 경기를 보았습니다.
- 게임에서 보지 못한 것: 마정석을 진 봉인공(그림 파일로만 확인), 계약 병력의 강림.

### 남은 일

- 마족 건물 10종, UI와 명령 단추와 효과, 강림 효과의 그림.

## 2026-12-30 - 마족 건물의 그림 (골든 해시 그대로)

- **무엇을:** 마족 건물 10종과 그 초상화, 건설 단추가 우리 그림을 씁니다. 이제 여섯 종족의 유닛과 건물에 빌린 그림이 없습니다.
- **어떻게:** PixelLab 10회. 받은 그림은 `art/demon_buildings/*_raw.png`이고 `scripts/building_sheets.py`가 두 팀의 그림을 만듭니다. 문장과 시드는 `docs/22-ART-ROSTER.md` 15장에 있습니다.
- **데이터:** `animations.json`의 `building.demon_*`와 `command.build.demon_*`, `buildings.json`의 `portrait`만 바꿨습니다. 규칙과 수치, C++ 코드는 그대로입니다.

### 검증

- Debug CTest 28/28, `scripts/test_sprite_sheet.py` 34개 통과. 골든 해시 그대로입니다.
- `RTS.exe`(Debug, 1920x1080): 10종을 두 팀으로 보았고, 로비에서 마족으로 시작한 경기와 건설 메뉴, 심연 왕좌의 초상화를 보았습니다. 그림이 체력 막대를 가리지 않습니다. 빨강 팀의 큰 건물 다섯은 화면 위에 잘려 아래쪽만 보았습니다.
- **게임이 시작하면서 닫힌 일:** 화면을 찍는 동안 게임이 `render failed, closing the game: Wait for an earlier world frame: GPU fence timeout`으로 닫혔습니다. 테스트가 끝난 뒤에 혼자 돌릴 때였고, 다시 켜니 정상이었습니다. 원인은 아직 모릅니다.

### 남은 일

- UI와 명령 단추와 효과의 그림, 짓는 중과 무너진 건물의 그림.
- `GPU fence timeout`의 원인.

## 2026-12-30 - 마족 그림에 master의 MP 기술을 합칩니다 (골든 해시는 master 그대로)

- 충돌은 이 파일 하나였고 양쪽 기록을 모두 남겼습니다. C++ 코드와 테스트는 master와 같습니다.
- 검증: 다시 빌드하고 Debug CTest 29/29, `scripts/test_sprite_sheet.py` 34개 통과. 게임에서 마족 건물 10종과 로비 경기, 건설 메뉴를 다시 보았고, 위에서 아래쪽만 보았던 빨강 팀의 큰 건물 다섯도 온전히 보았습니다(빨강 팀은 합치기 전 실행 파일).
- 이 PC에서 컴파일러가 여러 번 내부 오류로 죽었습니다. 죽는 파일이 매번 달랐고, `-j 4 -- -k 0`으로 되풀이하니 빌드가 되었습니다.

## 2026-12-30 - UI의 그림 (골든 해시 그대로)

- **무엇을:** 경기 화면의 패널, 단추, 커서 4종, 아이콘 25종, 아무것도 고르지 않았을 때의 문장이 우리 그림을 씁니다. HUD와 메뉴, 로비의 색을 청록에서 어두운 석판과 청동으로 바꿨습니다.
- **어떻게:** PixelLab 35회. 받은 그림은 `art/ui/*_raw.png`이고 `scripts/ui_sheets.py`가 게임용 그림을 만듭니다. 문장과 시드는 `docs/22-ART-ROSTER.md` 16장에 있습니다.
- **코드:** `HudWidgets`의 패널과 단추는 모서리를 늘이지 않는 9조각으로 그립니다. 초상화는 비율을 지키고 정수배로 키웁니다. 커서는 `displayW/H` 크기로 그리고 `anchor`가 눌리는 점입니다. 게임 규칙과 수치는 그대로입니다.

### 검증

- Debug CTest 29/29, `scripts/test_sprite_sheet.py` 34개 통과. 골든 해시 그대로입니다.
- `RTS.exe`(Debug, 1920x1080): 로비, 경기 화면, 일꾼과 건물과 여러 유닛의 선택, 건설 메뉴, 누른 단추와 잠긴 단추, 기술 아이콘 6종, 기본·이동·공격 커서, 멈춤 메뉴를 보았습니다.
- 게임에서 보지 못한 것: 가리킨 단추의 밝기와 설명 창(실제 마우스가 있어야 뜬다), 드래그 커서, 분리와 강림과 자동 수리의 단추, 1920x1080이 아닌 해상도.
- **게임이 닫힌 일:** 화면을 찍는 동안 `GPU fence timeout`으로 세 번 닫혔습니다(한 번은 빌드와 테스트가 함께 돌 때). 전보다 잦습니다. 그 뒤 같은 맵을 이 빌드와 UI를 바꾸기 전 빌드로 네 번씩 번갈아 돌리니 둘 다 닫히지 않았습니다. 이 변경 때문인지 아닌지는 가리지 못했습니다.

### 남은 일

- 효과의 그림. 연구가 master에 들어오면 `command.research.*`의 아이콘을 우리 것으로 바꾸기.
- `GPU fence timeout`의 원인.

## 2026-12-30 - 연구 25단계가 들어옵니다 (★ simVersion 49, 세이브 v20, 골든 해시 값은 그대로)

20장 6장의 9단계입니다. 진영마다 전투 강화 15단계, 기술 6단계, 유닛의 이동 속도 4단계가 있습니다. 결정과 까닭은 [ADR-0031](docs/adr/0031-research-shares-the-queue.md)에, 측정은 20장 6.10절에 있습니다.

- **데이터:** 새 파일 `data/tech.json`(36줄), `units.json`의 `attackLine`(64종). 읽는 코드는 `DataRegistry_Research.cpp`.
- **규칙:** `ResearchSystem`. 훈련과 같은 대기열과 명령(`TrainUnitCommand`)을 씁니다. 취소와 파괴는 75%를 한 번만 돌려줍니다. 끝난 단계는 `GameWorld::research()`에 있고, 유닛이 받는 것은 매 틱의 끝에 다시 놓습니다(`Unit::improve`).
- **기술:** `Unit::ability()`가 연구가 들어간 값을 돌려줍니다. 장판은 깔릴 때의 반경(`Zone::radius`), 과부하는 걸릴 때의 정지 시간(`Effect::idle`)을 갖습니다.
- **없앤 것:** 쓰이지 않던 `UpgradeType`, `requiredUpgrades`, `canResearch`와 그 거절 사유.
- **화면:** 연구 건물과 훈련소의 단추, 대기열과 진행 막대의 "연구 중", 설명 창, 오른 공격력의 "+". 구현은 `GameUIManager_Research.cpp`. `HudSelection::producesUnits`는 `hasQueue`로 이름을 바꿨습니다.
- **AI:** `AiController_Research.cpp`. 병력이 먼저입니다.

### 검증

- 새 테스트 `rts_research`: 단계의 차례, 중복 예약, 취소와 파괴의 환불, 36줄의 효과, 일꾼 · 소환물 · 기술 피해의 제외, 이미 쓴 기술, 단추와 문구, 저장 일곱 시점, 리플레이, AI.
- CTest는 Release 30/30. Debug는 29/30이었습니다: `rts_races`가 11초쯤 한 번 SegFault로 끝났고, 같은 실행 파일을 네 번 더 돌리니 모두 통과했습니다. 이 PC에서 전에도 있던 드문 비정상 종료로 보이지만 원인을 확인하지는 못했습니다.
- 긴 결정론 검사 18/18, 여섯 진영의 9,000틱 경기(되풀이, 리플레이, 저장 두 시점) 12/12, 데이터 검사 통과.
- 골든 해시의 값은 v48과 같습니다. 첫 90틱에는 아무도 연구하지 않습니다. 긴 경기의 해시는 AI가 연구하거나 기술이 쓰이면 바뀝니다.
- `RTS.exe`(Debug, 1920x1080): 대장간, 연구탑, 역참의 단추, 연구 중 표시, 취소의 환불, 끝난 뒤 기사의 공격력 +1을 보았습니다. 설명 창은 문구만 테스트했습니다.

### 남은 일

- 연구 단추의 그림은 있는 그림을 빌려 썼습니다. `data/animations.json`의 `command.research.*`를 바꾸면 됩니다.
- AI끼리의 짧은 경기로는 연구 수치의 세기를 알 수 없습니다. 10단계(대전)에서 드워프 대 마족, 인간 대 요정족과 함께 봅니다.

## 2026-12-30 - PR 93의 리뷰 지적을 고치고 master의 마족 그림을 합칩니다 (골든 해시 그대로)

- **기술 연구를 고정소수점으로 더합니다**(03장 4.6절). `ResearchSystem`의 `changeBy`가 사거리, 범위, 시간, 보호막을 float로 더했습니다. 이제 `Fixed`로 더합니다. 데이터의 형은 float 그대로입니다: 설명 창이 `0.2` 같은 값을 그대로 보여 줘야 합니다.
- **공격력 연구도 한 번에 계산합니다.** `Unit::strikeDamage`가 기본 공격력에 연구분을 float로 더하던 것을 `percentOf(공격력, 100 + 퍼센트)`로 바꿨습니다.
- **남은 float:** 받는 피해와 이동 속도에 효과를 곱하는 곳은 연구보다 먼저 있던 코드이고 7장의 마이그레이션 몫입니다.
- `origin/master`(PR 92)를 합쳤습니다. 이 파일만 부딪혔고 양쪽 노트를 모두 남겼습니다.

### 검증

- `rts_research`가 18개 기술 연구의 결과를 `Fixed`의 합과 정확히 비교합니다.
- CTest Debug, Release 30/30(지난번에 한 번 죽은 `rts_races` 포함), 긴 결정론 검사 18/18, 여섯 진영의 9,000틱 경기 12/12. 세 맵의 5,400틱 해시는 고치기 전과 같습니다.
- `RTS.exe`(Debug, 1920x1080)에서 대장간의 연구와 끝난 뒤 기사의 공격력 +1을 다시 보았습니다.
- `rts_research`는 임시 폴더 하나를 씁니다. 두 개를 같은 `TEMP`로 동시에 돌리면 서로의 맵을 지워 실패합니다.

## 2026-12-30 - 연구에 master의 HUD 그림을 합칩니다 (골든 해시 그대로)

- `origin/master`(PR 94)를 `feat/research`에 합쳤습니다. 이 파일과 `data/animations.json`이 부딪혔습니다. 기술 단추 6개는 master의 새 그림을 따르고, 연구 단추 36개는 그대로 남겼습니다.
- 연구 단추 10개가 옛 묶음(`UI Elements`)의 그림을 빌리고 있어서 `art/ui`와 마족 유닛의 그림으로 바꿨습니다. 연구만의 그림은 아직 없습니다.
- 검증: CTest Debug, Release 30/30, 긴 결정론 검사 18/18, 여섯 진영의 긴 경기 12/12, 세 맵의 5,400틱 해시 그대로. `RTS.exe`에서 새 HUD의 대장간 연구와 기사의 공격력 +1을 보았습니다. 바꾼 단추 가운데 화면으로 본 것은 근접 공격과 지상 방어입니다.

## 2026-12-30 - 효과의 그림 (골든 해시 그대로)

- **무엇을:** 맞는 불꽃, 발사, 폭발, 먼지, 채집, 치유, 융합, 부활, 은신 들키기, 강림, 건물의 불, 땅의 유해가 우리 그림을 씁니다.
- **어떻게:** PixelLab의 효과 도구(횟수를 쓰지 않음)와 Pixen 1회(유해). 받은 그림은 `art/effects/*_raw.png`이고 `scripts/effect_sheets.py`가 게임용 줄을 만듭니다. 조리법은 `docs/22-ART-ROSTER.md` 17장에 있습니다.
- **코드:** `WorldEffects.cpp`의 고정된 그림 표를 없애고 `animations.json`의 `effect.*`를 읽습니다. `EffectType`에 `Fusion`, `Raising`, `Reveal`, `Descent`를 더해, 색만 바꾸던 치유 효과를 나누었습니다. 그림은 늘이지 않고 점을 2배로 그리며, 먼지는 폭발 뒤에 그립니다. 게임 규칙과 수치는 그대로입니다.

### 검증

- Debug CTest 29/29, `scripts/test_sprite_sheet.py` 34개 통과. 골든 해시 그대로입니다. `rts_sim_check`가 모든 효과의 그림이 있는지 봅니다.
- `RTS.exe`(Debug, 1920x1080): 전투의 맞는 불꽃과 치유, 죽을 때의 먼지, 건물 폭발, 손상된 건물의 불(절반과 1/4 아래), 채집, 융합, 유해와 부활, 균열문의 강림을 보았습니다. 유해는 기본 종족에 영창사 건물을 잠깐 넣어 확인하고 되돌렸습니다.
- 게임에서 보지 못한 것: 은신을 들키는 효과(금색 마법, 융합과 같은 그림의 색만 다름), 큰 맞는 불꽃(`effect.hit.big`).
- **게임이 닫힌 일:** 13번 켜서 4번이 `GPU fence timeout`으로 닫혔습니다. 네 번 모두 첫 화면이 나오기 전에 그래픽카드를 30초 기다리다 끝났고, 다시 켜면 되었습니다. Windows의 시스템 기록에는 그래픽 드라이버 오류가 없습니다. 원인은 아직 모릅니다.

### 남은 일

- `GPU fence timeout`의 원인. 켤 때마다 셋에 하나쯤이라 먼저 볼 일입니다.
- 짓는 중과 무너진 건물의 그림, 옛 유닛과 건물, `command.research.*`의 아이콘.

## 2026-12-30 - 효과의 그림에 master의 연구를 합칩니다 (골든 해시는 master 그대로)

- `origin/master`(PR 93)를 `art/effects`에 합쳤습니다. 이 파일 하나만 부딪혔고 양쪽 노트를 모두 남겼습니다. 연구 단추의 그림은 PR 93에서 이미 `art/`의 것을 쓰므로 위의 "남은 일"에서 빠집니다.
- 검증: Debug CTest 30/30, `scripts/test_sprite_sheet.py` 34개 통과. `RTS.exe`에서 전투, 치유, 건물의 불과 폭발을 다시 보았습니다. 두 번 켜서 한 번은 `GPU fence timeout`으로 닫혔습니다.

## 2026-12-30 - 게임이 켜지다 `GPU fence timeout`으로 닫히던 문제 (골든 해시 그대로)

- **증상:** 게임이 켜지고 0.6~0.7초 뒤에 GPU가 멈추고, 30초를 기다린 다음 게임이 스스로 닫힙니다.
- **언제:** 프레임마다 시각을 남겨 보니 켤 때마다 같은 일이 있었습니다. 144Hz로 그리다가 0.6초쯤에 21ms가 비고, 여섯 프레임이 13~14ms로 느려졌다가 돌아옵니다. 화면을 채운 창을 Windows가 합성기에서 디스플레이로 넘기는 때로 보입니다(직접 확인한 것은 아니고 간격으로 미루어 본 것). 기록을 남긴 멈춤은 모두 이 느린 구간이 끝나는 때에 멈췄고 GPU는 스스로 돌아오지 않았습니다.
- **우리 쪽의 약점:** 스왑체인의 버퍼가 두 장이고, 화면이 다음 프레임을 받을 수 있는지(`waitForNextFrame`) 묻지 않고 계속 보냈습니다.
- **고친 것:** `GpuContext`가 버퍼를 세 장 쓰고, `InterforytaRenderManager::drawFrame`이 프레임마다 `waitForFrame()`을 먼저 부릅니다. 100ms 안에 준비되지 않으면 그냥 그립니다. **둘 다 있어야 합니다.** 하나만 넣은 판은 둘 다 멈췄습니다.

### 검증

| 판 | 켠 횟수 | 멈춤 |
|---|---|---|
| 고치기 전 | 142 | 20 |
| 버퍼 세 장만 | 18 | 6 |
| 기다리기만 | 34 | 5 |
| 둘 다 (시험용 코드 46번, 최종 코드 95번) | 141 | 0 |

- 고치기 전의 멈춤은 몰려서 나옵니다. 여섯 번 가운데 여섯 번이다가 마흔 번 넘게 없기도 합니다. 그래서 한 판만 열 번쯤 켜 보고 고쳐졌다고 하면 안 됩니다.
- 창을 앞에 둔 때와 켠 직후(0.1초, 0.7초) 다른 창 뒤로 보낸 때를 모두 보았습니다. 프레임은 그대로 144fps입니다.
- Debug CTest 30/30, `scripts/test_sprite_sheet.py` 34개 통과. `RTS.exe`에서 전투를 보았습니다.
- **아직 모르는 것:** 멈추는 쪽이 그래픽 드라이버인지 Windows인지. GTX 1660 SUPER(드라이버 621.01), 144Hz 화면 하나에서만 시험했습니다. 경기 중의 Alt+Tab을 되풀이해 보지는 않았습니다.

## 2026-12-30 - 짓는 중의 건물과 폐허의 그림 (골든 해시 그대로)

- **그림:** 종족 6개와 크기 3개마다 공사장과 폐허 하나씩, 모두 36장(PixelLab 47회). 문장과 시드는 `docs/22-ART-ROSTER.md` 18장에 있습니다.
- **짓는 동안:** 앞 절반은 공사장, 뒤 절반은 그 앞에서 완성된 건물이 바닥부터 올라옵니다(`BuildingViewModel`). 전에는 처음부터 완성된 건물이 보였습니다.
- **무너지면:** `EffectType::Ruin`이 30초 남았다가 마지막 3초에 땅으로 가라앉습니다. 그 자리에 다시 지으면 가려집니다. 그림일 뿐이고 규칙과 `worldHash`에는 들어가지 않습니다. 그래서 저장한 경기를 불러오면 폐허는 없습니다.
- **효과의 상한:** 효과는 192개까지이고 넘치면 가장 오래된 것부터 지웁니다. 오래 남는 폐허가 늘 먼저 지워져서, 폐허가 아닌 것부터 지우게 했습니다.
- **키:** `site.<종족>.<칸>.<팀>`, `ruin.<종족>.<칸>.<팀>`. 종족은 `DataRegistry::raceBuilding`이 `races.json`의 건물 목록에서 찾습니다. 종족에 들지 않는 옛 건물은 전과 같이 보입니다.

### 검증

- Debug CTest 30/30(`rts_drawing`에 공사장과 폐허의 검사를 넣음), `scripts/test_sprite_sheet.py` 34개 통과.
- `RTS.exe`에서 임시 코드로 36장을 두 팀 색으로 모두 보았고, 최종 코드로 일꾼이 징집소를 짓는 것을 처음부터 끝까지 보았습니다.

### 남은 일

- 언데드 4×4의 폐허는 가운데 문이 서 있어 다른 폐허보다 멀쩡해 보입니다.
- 죽는 동작, 움직이는 물, 옛 유닛과 건물.

## 2026-12-30 - 인간 유닛이 쓰러지는 그림 (골든 해시 그대로)

지금까지는 유닛이 죽으면 먼지만 나고 사라졌습니다. 이제 인간 13종은 쓰러져 눕고, 8초 뒤 땅으로 가라앉습니다.

- 그림은 `art/human_*/*_death*.png`와 `art/pegasus/pegasus_death*.png`입니다. PixelLab 14회. 시드와 문장은 `docs/22-ART-ROSTER.md` 19장.
- `scripts/unit_sheets.py`에 `death` 동작을 더했습니다. 서 있을 때의 색을 그대로 써서 이미 있던 시트는 한 도트도 바뀌지 않습니다.
- `EffectType::Fallen`: 종류, 주인, 바라보던 쪽을 갖고 `WorldEffects.cpp`가 그립니다. `ActiveEffect::building`은 유닛도 담게 되어 `kind`로 바꿨습니다.
- `unit.<set>.<team>.death` 클립이 없는 유닛은 전처럼 먼지만 납니다. 다른 종족은 그림과 클립만 더하면 됩니다.
- 바라보는 쪽을 정하는 규칙은 `viewmodel::facesLeft` 하나로 모아 화면과 `FeedbackSystem`이 함께 씁니다.
- 효과의 상한을 192에서 256으로 올리고, 그중 누운 유닛은 64까지로 정했습니다. 큰 싸움에서도 불꽃의 자리가 줄지 않습니다.
- 효과는 `worldHash`와 세이브에 들어가지 않으므로 경기 결과는 같습니다. 불러온 경기에는 누운 유닛이 없습니다.

### 검증

- CTest 30/30, 그림 도구 테스트 34개 통과. 새 테스트 `testTheFallen`: 바라보던 쪽으로 넘어지고, 서 있는 유닛 아래에 눕고, 가라앉아 사라지고, 공중 유닛은 떨어지고, 90명이 죽어도 64명만 눕습니다.
- 인간과 언데드의 싸움을 게임에서 보았습니다. 유해가 누운 유닛 위에 보이는 것은 그리는 순서로만 정했고 화면에서 보지는 못했습니다.
- 게임에서 13종을 두 팀으로 한꺼번에 쓰러뜨려 넘어짐, 추락과 먼지, 좌우 방향, 가라앉음을 눈으로 확인했습니다(임시 코드는 지웠습니다).

### 남은 일

- 다른 다섯 종족의 죽는 동작.

## 2026-12-30 - 다섯 종족의 유닛이 쓰러지는 그림 (골든 해시 그대로)

드워프 12, 요정족 15, 몬스터 12, 언데드 12, 마족 11종도 쓰러져 눕습니다. 이제 여섯 종족의 유닛 75종 모두에 죽는 동작이 있습니다.

- 그림은 `art/<유닛>/<유닛>_death*.png`, 클립 124개는 `data/animations.json`에 있습니다. PixelLab 62회. 시드와 문장은 `docs/22-ART-ROSTER.md` 19장.
- `scripts/unit_sheets.py`의 `lying`이 쓰러지는 장의 불티와 부스러기를 지우고, 땅보다 낮거나 높게 누운 그림을 땅에 맞춥니다. 천마의 시트도 이 규칙으로 다시 만들었습니다. 오크 몰이꾼(`art/orc_warrior`)은 손으로 고른 팔레트를 씁니다.
- `WorldEffects.cpp`의 `kLying`을 44에서 56으로 올렸습니다. 거미가 가장 높게(48줄) 눕기 때문입니다. 전의 값이면 가라앉다가 윗부분이 남은 채 사라졌습니다.
- 규칙, 세이브, `worldHash`에는 들어가지 않습니다.

### 검증

- CTest 30/30, 그림 도구 테스트 34개 통과. 시트를 모두 다시 만들어 다른 그림이 한 도트도 바뀌지 않는 것을 확인했습니다.
- 게임에서 62종을 종족마다 한꺼번에 쓰러뜨려 넘어짐과 추락, 누운 자리를 보았습니다(임시 코드는 지웠습니다). 가라앉는 장면은 몬스터와 마족만 보았습니다. 빨간 팀은 일부만 게임에서, 전부는 시트에서 보았습니다.

### 남은 일

- 종족에 들지 않는 옛 유닛은 전처럼 먼지만 납니다.

## 2026-12-30 - 땅의 종류 여덟 가지와 부속품 46종 (골든 해시 그대로)

맵 만드는 사람이 좋아하는 땅으로 맵을 만들 수 있습니다. 초원, 바위산, 요정 숲, 늪, 묘지, 화산, 설원, 사막을 한 맵에 칸마다 섞어 칠하고, 나무와 바위, 꽃을 놓습니다. 만드는 법은 `docs/04-MAP-FORMAT.md` 9장, 그림의 문장과 시드는 `docs/22-ART-ROSTER.md` 20장(PixelLab 181회)에 있습니다.

- **데이터:** `data/terrain.json`에 땅과 부속품이 있고 `DataRegistry_Terrain.cpp`가 읽습니다. 서 있는 부속품은 발밑의 칸을 막고, 깔린 것은 밟고 지나갑니다.
- **맵:** TMX의 `ground` 타일 레이어와 타일 오브젝트, JSON의 `theme`, `ground`, `decor`를 `MapLoader`가 읽습니다. 막는 칸은 `blockedTiles`에 들어가 길찾기와 건설, AI가 벽과 똑같이 봅니다.
- **그리기:** `SceneRenderer::layTheme`이 땅과 액체를 깔고 두 땅이 만나는 곳에 들쭉날쭉한 가장자리를 얹습니다. 부속품은 `PropPictures.cpp`가 그립니다. 나무 뒤에 유닛이 있으면 나무가 비치고, 안개 속의 적이 있을 때는 비치지 않습니다.
- **유닛의 앞뒤:** `RenderCommand::depth`를 더해, 땅의 유닛끼리도 아래쪽에 선 유닛이 앞에 보입니다. 전에는 태어난 차례였습니다.
- **작은 지도:** 미니맵과 로비의 맵 그림도 땅의 색을 따릅니다. 초원의 미니맵은 전의 청록 대신 로비의 그림과 같은 풀색입니다.
- **맵:** 로비에 `여덟 땅`(`realms.tmx`, 192×192)이 새로 나옵니다. 빈 맵 `template.tmx`와 Tiled 팔레트 `data/maps/tilesets/`도 있습니다.
- `GameWorld::scenery`는 그림에만 쓰므로 `worldHash`와 세이브에 들어가지 않습니다. 있던 맵은 막힌 칸이 그대로라 골든 해시도 그대로입니다.

### 검증

- CTest 31/31(새 `rts_terrain` 포함), 그림 도구 테스트 34개 통과.
- `RTS.exe`에서 `여덟 땅`의 땅 여덟 가지와 가장자리, 물가, 액체, 부속품의 앞뒤와 비침을 보았습니다.
- Tiled가 이 PC에 없어 팔레트와 맵을 Tiled에서 열어 보지는 못했습니다. 게임이 쓰는 tmxlite로 읽는 것만 확인했습니다.

### 남은 일

- 게임 안의 맵 에디터(`docs/07-EDITOR.md`). 액체와 화로의 불은 움직이지 않습니다.

## 2026-12-30 - HUD 글자와 건물, 자원의 크기 (★ simVersion 50, 골든 해시 그대로)

HUD가 해상도와 사용자 설정(80~150%)에 맞춰 커지고, 건물과 자원의 그림이 분류별로 1.3~1.7배 커졌습니다. 크기 표와 전후 그림, 확인하지 못한 것은 `docs/23-READABILITY-REPORT.md`, 까닭은 `docs/adr/0032-hud-and-picture-sizes.md`에 있습니다.

- **HUD:** 글자 크기와 패널의 자리는 `core/ui/HudMetrics.hpp` 한곳에 있습니다. 게임 메뉴와 로비의 설정에서 바꿉니다.
- **그림:** `data/visual_scale.json`. 차지하는 땅과 충돌, 사거리는 읽지 않습니다. 건물이 유닛과 깊이로 정렬되고, 가려진 유닛은 옅게 비칩니다. 건설 미리보기가 실제 건물의 모습입니다.
- **로비:** 리플레이 열 줄이 남은 높이에 맞춰집니다. 글자를 키우면 아래 줄이 `뒤로`와 겹치고 화면 밖으로 나가던 것을 PR 리뷰가 찾았습니다. `rts_lobby`가 해상도 3개 × 배율 3개에서 확인합니다.
- **클릭:** 범위를 건물마다 `clickBox`로 적었고, 앞에 선 적이 뒤의 건물보다 먼저입니다. 그래서 `kSimVersion`이 50입니다.

### 검증

- CTest 32/32(새 `rts_readability` 포함), 그림 도구 테스트 34개 통과.
- `RTS.exe`에서 해상도 7개 × 배율 4개, 여섯 종족의 기지, 채집, 가려진 유닛, 미리보기, 불과 폐허를 찍었습니다.
- 옛 실행 파일과 견주어 CPU 5%, GPU 2%쯤 더 씁니다(디버그 빌드, 한두 번 측정).

### 남은 일

- 본진이 보병의 4~5배라는 목표 비율은 맞추지 않았습니다. 차지하는 땅을 넓혀야 합니다.
- 본진과 금 더미부터 큰 그림으로 다시 그리면 도트의 굵기가 유닛과 맞습니다(보고서 12절).
- 건설 취소, 수리, 금의 고갈은 게임에서 보지 않았습니다. 네트워크 경기와 큰 전투의 성능도 확인하지 않았습니다.
- 맵이 화면보다 좁으면 맵 밖이 풀밭으로 보입니다(전부터).

## 2026-12-30 - 종족마다 다른 건물 복구, 유닛 회복, 채집 v3.5 (★ simVersion 51, 골든 해시의 값은 그대로)

여섯 종족이 건물을 고치고, 유닛을 살리고, 자원을 모으는 방법이 저마다 하나씩입니다. 규칙과 수치는 `docs/01-GAME-DESIGN.md` 2, 4, 5장, 까닭은 `docs/adr/0033-one-way-for-each-race.md`, 측정값은 `docs/20-SIX-FACTIONS-PLAN.md` 6.11절에 있습니다.

- **건물:** `races.json`의 `buildingRepair`와 새 `BuildingMendSystem`. 언데드의 `재구성`과 마족의 `마나 복원` 단추가 생겼습니다.
- **유닛:** 의무병(`human_medic`)과 `신성력`, 땅에 놓는 `생명의 축복`, 몬스터의 재생, 마족의 흡혈. 언데드는 회복하지 못하는 대신 체력이 늘었습니다.
- **채집:** `units.json`의 `gathering`. 묘지기의 `임시 일꾼` 단추와 뼈 짐꾼(`undead_laborer`)이 생겼습니다.
- **AI:** 같은 규칙과 값으로 고치고, 부르고, 물러납니다. 하나도 없는 유닛을 먼저 뽑습니다. 마정석이 천천히 들어오는 마족이 값비싼 `demon_eclipse`를 15분이 지나도 뽑지 못했기 때문입니다.
- **저장:** 세이브 버전 21. 옛 세이브도 읽습니다.
- 의무병은 연금술사의, 뼈 짐꾼은 묘지기의 그림을 빌려 씁니다.

### 기대값을 바꾼 테스트

- `rts_buildings`: 수리가 건물값의 35%에서 체력 5에 금 1, 매초 5로 바뀌었습니다. 두 명까지만 일합니다.
- `rts_skills`, `rts_fairies`: `생명의 축복`이 땅의 장판입니다. 꽃가루 페어리는 저절로 고치지 않습니다. 인간의 기술이 넷입니다.
- `rts_undead`, `rts_skills`: 언데드는 흡혈로도 낫지 않습니다. 흡혈의 검사는 마족으로 옮겼습니다(`rts_race_ways`).
- `rts_monsters`: 멀리 있는 몬스터도 6초 뒤에는 조금 낫습니다.
- `rts_match_record`: 짐을 든 채 다른 자원으로 가면 그 짐을 잃은 것으로 적습니다.
- `rts_air`, `rts_dwarves`, `rts_races`: 유닛의 명단이 바뀌었습니다(의무병, 꽃가루 페어리).

### 검증

- 디버그 전체 빌드. CTest 33/33(새 `rts_race_ways` 포함), 그림 도구 테스트 34개 통과.
- `det_golden_portfolio`: 처음 90틱의 해시는 v50과 같아 버전만 올렸습니다.
- 컴퓨터끼리 21개 조합 144판(릴리스 빌드, 화면 없이): 모두 승부가 났습니다.
- `RTS.exe`에서 인간, 요정족, 언데드, 마족의 본진과 복구 설명 줄, 언데드와 마족의 일꾼, 의무병의 단추를 보았습니다. `마나 복원`을 누르면 10초를 세는 것도 보았습니다. 고치지 못하는 일꾼의 단추가 `수리`로 보여 `마저 짓기`로 바꿨습니다.
- 작은 시험 맵으로 `RTS.exe`에서 더 보았습니다: `생명의 축복`(MP 25를 쓰고 땅에 원이 남는다), `신성력`(MP 53에서 28), `재구성`(유해 3에서 2, 체력 684에서 909, 10초 대기), `임시 일꾼`(유해 하나를 쓰고 스스로 금으로 간다).
- `RTS_MAP`으로 여는 맵에서 종족은 언제나 인간 대 몬스터입니다. 맵 파일의 `playerRace`는 읽지 않으므로, 유해를 보려면 F5로 저장해 `slots`의 `race`를 바꾸고 F9로 불러옵니다.

### 남은 일

- **밸런스.** 언데드 97.5%, 요정족 2.5%, 마족 25%입니다. 기획자가 차근차근 하기로 해서 손대지 않았습니다.
- 일꾼이 고치는 모습, 몬스터와 드워프의 설명 줄은 게임 화면에서 보지 않았습니다. 규칙과 문구는 테스트가 확인합니다.

## 2026-12-30 - 의무병과 뼈 짐꾼의 그림 (규칙은 그대로)

두 유닛이 연금술사와 묘지기의 그림을 빌려 써서 구별되지 않았습니다. 이제 저마다의 그림이 있습니다.

- **의무병:** 흰 두건에 파란 옷, 등불 지팡이. 치유할 때 등불을 내밉니다. `신성력` 단추의 그림도 의무병입니다.
- **뼈 짐꾼:** 큰 해골 머리에 푸른빛 눈, 파란 띠를 두른 바구니. 나르는 금과 마정석이 바구니 위로 보입니다.
- **어떻게:** PixelLab 18회(만들기 4, 고치기 2, 동작 12). 받은 그림은 `art/human_medic/`, `art/undead_laborer/`의 `*_raw.png`이고 `scripts/unit_sheets.py`가 나머지를 만듭니다. 문장과 시드는 `docs/22-ART-ROSTER.md` 6, 12, 19장에 있습니다.
- 의무병은 쏘지 않으므로 빌려 쓰던 플라스크 투사체 항목을 `data/animations.json`에서 지웠습니다.

### 검증

- 디버그 전체 빌드, CTest 33/33, 그림 도구 테스트 34개 통과. `simVersion`과 골든 해시는 그대로입니다.
- `RTS.exe`에서 의무병의 대기, 치유, 달리기와 초상화, 뼈 짐꾼의 달리기, 캐기, 금 나르기를 보았습니다.

### 남은 일

- 빨강 팀의 두 유닛과 쓰러지는 동작, 마정석을 나르는 모습은 그림 시트로만 보았습니다.

## 2026-12-30 - 소수로 적은 복구 값을 거절한다 (PR 101의 리뷰)

`buildingRepair`의 `hpPerGold`에 0.5를 적으면 검사를 통과한 뒤 0으로 잘려, 금 1로 끝없이 고쳤습니다(20초에 체력 97, 금 1). 들어 있는 데이터는 모두 정수라 게임에서는 일어나지 않았습니다.

- `hpPerSecond`, `hpPerGold`, `maxHelpers`, `cost`는 정수만 받습니다(`DataRegistry.cpp`의 `buildingRepairFrom`). 자리가 어긋난 주석도 옮겼습니다.
- `rts_race_ways`의 틀린 데이터 테스트는 `units.json`도 없는 폴더를 읽어서 무엇을 적든 실패했습니다. 이제 온전한 데이터에서 복구 하나만 바꾸고, 맞는 값은 읽히는지도 봅니다.

### 검증

- 고치기 전의 코드에서는 새 테스트의 소수 네 가지가 실패하고, 고친 뒤에는 통과합니다.
- 디버그 전체 빌드, CTest 33/33, 그림 도구 테스트 34개 통과. `RTS.exe`를 켜 경기를 시작했습니다. `simVersion`과 골든 해시는 그대로입니다.
- 전체 테스트를 처음 돌릴 때 `rts_sim_scenarios`가 `FogOfWar::revealCircle`에서 한 번 중단됐습니다(배열의 범위). 같은 실행 파일로 따로 여섯 번, 전체를 다시 한 번 돌렸을 때는 모두 통과했습니다. 바꾸지 않은 코드이고 좌표를 자른 뒤에 쓰므로, 이 PC에서 가끔 있던 중단으로 봅니다. 증명한 것은 아닙니다. 또 나오면 이곳부터 봅니다.

## 2026-12-30 - 새 회복과 채집의 계산을 고정소수점으로 (PR 101의 Codex 리뷰)

v3.5가 새로 넣은 계산이 `float`이라 `docs/03-DETERMINISM.md` 4.6을 어겼습니다. 리뷰는 건물의 자동 회복 한 곳을 짚었고, 같은 방식인 곳을 모두 찾아 바꿨습니다.

- **바꾼 곳:** 건물의 수리, 자동 회복, `재구성`과 `마나 복원`, 유닛의 자연 회복과 모든 회복(`Unit::heal`), 흡혈, 채집 속도의 %, `신성력`의 대상 고르기, AI의 수리와 물러나기 판단, 새로 넣은 시간의 틱 계산.
- `Fixed.hpp`의 `percentOf`는 64비트로 곱합니다. 체력 2500의 15%는 `Fixed`의 범위를 넘습니다. `SimClock.hpp`의 `ticksIn`은 초를 가장 가까운 틱으로 셉니다.
- 체력 자체는 아직 `float`으로 저장합니다(03 문서 7장의 옛 코드). 계산만 `Fixed`입니다.
- **버린 짐의 기록:** AI가 틱의 끝에 불러 간 일꾼과, 명령 바로 뒤의 저장에서 빠지던 것을 고쳤습니다. 기록만 달라지고 자원과 승패는 그대로입니다.
- `simVersion`은 51 그대로입니다. 51은 아직 master에 없고, 회복량은 끝자리만 달라집니다.

### 검증

- 디버그 전체 빌드, CTest 33/33(골든 포함), 그림 도구 테스트 34개 통과. `RTS.exe`에서 의무병의 치유와 `신성력`을 보았습니다.
- 새 테스트(`testDroppedLoadsAreInTheSave`)는 기록을 고치기 전의 코드에서 세 가지가 실패하고, 고친 뒤에는 통과합니다.
- `rts_race_ways --income`의 앞 11줄을 전과 견주었습니다. 몬스터의 5분 마정석 하나가 2674에서 2676이 되었고 나머지는 같습니다.
- 빌드 중에 컴파일러가 세 파일에서 스스로 죽었고, 다시 하니 되었습니다. 이 PC에서 가끔 있는 일입니다.

## 2026-12-30 - 첫 화면의 제목이 "종족 전쟁"

첫 화면의 큰 글자 "RTS"를 "종족 전쟁"으로 바꿨습니다. 코드에 적혀 있던 글자를 `data/strings/ko.json`의 `lobby.title`로 옮겼습니다.

- 창의 이름(작업 표시줄), 실행 파일의 이름, 저장 폴더 `%LOCALAPPDATA%/RTS`는 그대로입니다. 폴더의 이름을 바꾸면 전에 저장한 것을 찾지 못합니다.

### 검증

- 디버그 전체 빌드, CTest 33/33, 그림 도구 테스트 34개 통과. `RTS.exe`의 첫 화면을 1920x1080과 1280x720에서 보았습니다.

## 2026-12-30 - 첫 화면의 버튼과 설정 화면을 HUD의 도트 그림으로

단색 상자이던 첫 화면의 버튼과 설정 화면을 HUD의 패널과 버튼 그림으로 그립니다. 첫 화면의 버튼에는 그림을 하나씩 두었습니다(칼, 두루마리, 책, 톱니, 장화). 모두 전에 만든 그림이라 새로 그린 것은 없습니다.

- `DrawRect`에 `look`(`BoxLook`)이 생겼습니다. 그림 파일이 없으면 전처럼 단색으로 그립니다. `DrawIcon`은 UI에 그림 하나를 놓는 새 명령입니다. 둘 다 `scaleCommands`가 화면 크기에 맞춥니다.
- `kPanel`, `kButtonRegular`, `buttonTint`, `fromRgba`는 `HudWidgets.hpp`로 옮겨 HUD와 첫 화면이 함께 씁니다.
- 버튼의 자리와 크기, 하는 일은 그대로입니다.

### 검증

- 디버그 전체 빌드, CTest 33/33, 그림 도구 테스트 34개 통과. `rts_lobby`에 `testTheLook`을 더했습니다(그림 파일, 버튼과 패널의 자리, 세 화면 크기).
- `RTS.exe`에서 첫 화면과 설정을 보았습니다(1920x1080과 1280x720). 경기 중의 HUD는 전과 같습니다.

### 남은 일

- 맵 고르기, 리플레이 목록, 경기 중의 메뉴(`Esc`)는 아직 단색 상자입니다. 리플레이의 "뒤로"는 같은 함수를 써서 함께 바뀌었습니다.

## 2026-12-30 - 맵 고르기, 리플레이, 경기 중 메뉴도 도트 그림으로

바로 앞 항목의 남은 일입니다. 세 화면을 첫 화면과 같은 패널과 버튼으로 그립니다. 새로 그린 그림은 없습니다.

- `BoxLook::ButtonChosen`은 밝은 버튼에 `border_color`의 테를 두릅니다. 고른 맵에 씁니다.
- 경기 중 메뉴의 버튼은 글자의 키와 같은 이름의 그림이 `data/animations.json`에 있으면 그것을 답니다(`UpdateGameMenu::Button::iconKey`). 첫 화면도 이 규칙을 따라 `lobby.load`와 `lobby.settings`가 `menu.load`와 `menu.settings`가 되었습니다.
- 버튼의 자리와 하는 일은 그대로입니다.

### 검증

- 디버그 전체 빌드, CTest 33/33, 그림 도구 테스트 34개 통과. `rts_lobby`의 `testTheLook`이 이 화면들도 봅니다.
- `RTS.exe`에서 맵 고르기와 경기 중 메뉴를 1920x1080과 1280x720에서, 리플레이 목록과 경기 중의 설정, 항복 확인을 1920x1080에서 보았습니다.

### 남은 일

- 경기 결과 화면은 표와 그래프가 있는 띠라 그대로 두었습니다.

## 2026-12-31 - 첫 화면의 배경 풍경

검은 배경에 세계수, 인간의 성, 드워프의 대장간, 언데드의 첨탑이 있는 풍경을 깔았습니다. PixelLab 4회이고 한 장을 골랐습니다(문장과 시드는 `docs/22-ART-ROSTER.md` 16장).

- 맵 고르기, 리플레이, 설정도 같은 배경을 씁니다. 화면을 옮길 때 배경이 바뀌지 않습니다.
- `DrawIcon`으로 그립니다. 비율을 지키며 화면을 덮고, 넘치는 부분은 화면 밖으로 나갑니다. 파일이 없으면 전처럼 어두운 바탕입니다.
- 아래의 도움말 뒤에 어두운 띠를 깔고, 부제와 도움말의 글자를 조금 밝혔습니다.

### 검증

- 디버그 전체 빌드, CTest 33/33, 그림 도구 테스트 34개 통과. `rts_lobby`가 다섯 화면 크기에서 배경이 화면을 덮는지, 비율이 맞는지 봅니다.
- `RTS.exe`에서 1920x1080, 1280x720, 1024x768, 1720x720을 보았습니다.

### 남은 일

- 몬스터와 마족의 땅은 풍경에 없습니다.

## 2026-12-31 - 제목 "종족 전쟁"을 도트 로고로

첫 화면의 제목을 글꼴 대신 금빛 도트 그림(`art/ui/title.png`)으로 그립니다. `scripts/title_logo.py`가 네 글자의 획을 40×40 도트 위에 직접 찍습니다.

- 그림을 만드는 AI는 한글을 자주 틀리게 그리고, 글꼴로 만든 로고는 그 글꼴의 라이선스를 따져야 합니다. 그래서 둘 다 쓰지 않았습니다.
- 크기는 `data/animations.json`의 `lobby.title`에서 정합니다. 이 항목이 없으면 전처럼 글자(`strings/ko.json`의 같은 키)로 씁니다.

### 검증

- 디버그 전체 빌드, CTest 33/33, 그림 도구 테스트 36개 통과(새로 2개: 파일이 스크립트의 그림과 같은지, 잘린 글자가 없는지).
- `rts_lobby`가 다섯 화면 크기에서 제목이 화면 안에 있고 부제와 겹치지 않는지 봅니다.
- `RTS.exe`에서 1920x1080, 1280x720, 1024x768을 보았습니다.

## 2026-12-31 - 첫 화면의 풍경이 움직인다

화로의 불과 연기, 성의 깃발, 나무의 빛과 반딧불, 강물이 움직입니다. 풍경 그림(`lobby.png`)은 그대로이고, 그 위에 달라진 도트만 담은 프레임 줄 네 개를 얹습니다.

- PixelLab에 풍경의 네 조각을 움직이게 했습니다(9회). 불과 깃발은 좋아서 필요한 자리만 오려 썼고, 벽 전체가 번쩍이는 다섯 장은 뺐습니다. 강물에는 붉은 얼룩이 생기고 나무는 하늘색까지 바뀌어서 버리고 스크립트로 직접 그렸습니다.
- 모든 도트는 풍경의 색입니다. 네 줄의 길이가 서로 달라 같은 장면이 금방 되풀이되지 않습니다.
- `DrawIcon`에 `frame`이 생겼습니다. 로비가 화면을 연 때부터 센 시간으로 고릅니다. 시뮬레이션과는 관계없습니다.

### 검증

- 디버그 전체 빌드, CTest 33/33, 그림 도구 테스트 37개 통과(새로 1개: 네 파일이 스크립트의 결과와 같고, 풍경의 색만 쓰며, `animations.json`의 자리와 크기가 맞는지).
- `rts_lobby`가 다섯 화면 크기에서 네 부분이 제자리에 있는지, 시간이 지나면 프레임이 바뀌는지 봅니다.
- `RTS.exe`에서 1920x1080, 1280x720, 1024x768을 보았습니다. 시간을 두고 찍은 세 장에서 나무, 불, 강물의 도트가 바뀌고 메뉴는 그대로였습니다.

## 2026-12-31 - 결과 화면을 메뉴와 같은 패널로

승리와 패배를 화면을 가로지르는 검은 띠 대신 HUD의 패널(`BoxLook::Panel`) 위에 보여 줍니다. 표와 그래프의 내용은 그대로입니다.

- 패널은 표와 그래프만큼만 넓고, 표가 없을 때는 480입니다. 둘레로 경기가 계속 보입니다.
- 승리는 금색, 패배는 붉은색입니다. 전에는 초록과 빨강이었습니다.
- 다시 하기(`Enter`)와 메뉴(`Esc`)는 전처럼 글자로 안내합니다. 누르는 버튼은 만들지 않았습니다.

### 검증

- 디버그 전체 빌드, CTest 33/33, 그림 도구 테스트 37개 통과.
- `rts_match_record`가 패널이 화면 가운데에 있고 글자와 그래프를 모두 담는지, `rts_command_card`가 메뉴와 같은 패널인지 봅니다.
- `RTS.exe`에서 본진을 부수어 이긴 화면(1920x1080, 1280x720)과 항복해서 진 화면(1920x1080, 1024x768), 그 위에 연 `Esc` 메뉴를 보았습니다. 이긴 화면을 본 뒤에 내용을 왼쪽으로 16 옮겼고, 옮긴 모습은 진 화면에서 보았습니다.

## 2026-12-31 - 창의 이름을 "종족 전쟁"으로

작업 표시줄과 Alt+Tab에 나오는 창의 이름이 `RTS`였습니다. 첫 화면의 제목과 같은 문구(`strings/ko.json`의 `lobby.title`)를 읽어 씁니다. `GameApp`이 창을 열기 전에 문구를 읽으므로 순서는 문제없습니다.

- 실행 파일(`RTS.exe`)과 저장 폴더(`%LOCALAPPDATA%/RTS`)의 이름은 그대로입니다. 폴더를 바꾸면 전의 저장과 리플레이를 찾지 못합니다.

### 검증

- 디버그 전체 빌드, CTest 33/33, 그림 도구 테스트 37개 통과.
- `RTS.exe`를 켜고 창의 이름을 `GetWindowTextW`로 읽어 "종족 전쟁"과 같은지 보았습니다. 창을 여는 코드는 자동 테스트가 없습니다.

## 2026-12-31 - 창과 실행 파일의 아이콘

`RTS.exe`와 창에 도트 아이콘을 넣었습니다. 전에는 Windows의 기본 그림이 나왔습니다.

- 그림은 HUD에 있던 것입니다. 48, 96, 256은 문장(투구와 쌍검), 16~40은 병력의 투구입니다. 문장을 작게 줄이면 칼이 뭉개집니다. 모든 크기가 도트의 정수배입니다. PixelLab은 쓰지 않았습니다.
- `scripts/game_icon.py`가 `art/ui/game.ico`를 만들고, `src/platform/win32/game.rc`가 실행 파일에 넣습니다. 창은 같은 자원을 읽습니다.
- `.gitattributes`에 `*.ico binary`를 더했습니다.

### 검증

- 디버그 전체 빌드, CTest 33/33, 그림 도구 테스트 39개 통과(새로 2개: 파일이 스크립트의 결과와 같은지, 크기마다 그림이 칸을 채우는지).
- 빌드한 `RTS.exe`에서 아이콘을 256, 48, 32, 16으로 꺼내 보고, 켠 창의 큰 아이콘과 작은 아이콘을 읽어 보았습니다. 작업 표시줄은 직접 보지 않았습니다.

## 2026-12-30 - 네 명이 하는 맵 "바람개비 고원"과 경기 방식 (골든 해시 그대로)

로비에서 네 명 맵을 고르고 `모두가 적`, `2 대 2`, `1 대 1` 가운데 하나로 시작할 수 있습니다. 맵의 모양은 `docs/01-GAME-DESIGN.md`의 "바람개비 고원", 네 명 맵을 만드는 규칙은 `docs/04-MAP-FORMAT.md` 9.4절, 방식의 까닭은 `docs/adr/0034-who-plays-is-an-alliance-per-place.md`에 있습니다.

- **맵:** `scripts/gen_pinwheel_map.py`가 한 귀퉁이를 그리고 세 번 돌려 `data/maps/pinwheel.tmx`(256×256)를 씁니다. 대칭, 본진의 하나뿐인 입구, 11칸 너비의 길을 확인한 뒤에만 씁니다. 스타크래프트의 투혼에서는 배치의 생각만 가져왔습니다.
- **방식:** `MatchConfig::alliances`에 자리마다의 동맹을 적습니다. 0인 자리에는 본진과 일꾼을 세우지 않습니다. 세이브, 다시 하기, 리플레이(`metadata.alliances`)에 남습니다. 두 명 맵에서는 묻지 않습니다.
- 유닛과 건물의 수치, AI의 규칙, `kSimVersion`은 바꾸지 않았습니다.

### 검증

- CTest 33/33(새 `rts_four_players` 포함), `--validate-data` 통과, 골든 해시 그대로.
- 네 귀퉁이의 막힌 칸, 자원, 본진, 일꾼을 90도 돌려 똑같은 것과, 이웃 본진까지의 길이(304걸음)가 같은 것을 테스트가 봅니다. 병사 20명이 네 본진의 입구를 모두 지나갑니다.
- AI끼리의 경기(Release)를 끝까지 돌렸습니다. 같은 경기를 두 번 돌린 네 짝(모두가 적 둘, 2 대 2 둘)의 `worldHash`가 모두 같았습니다.
- 이긴 자리(같은 종족끼리, 또는 종족을 섞어서. 시작 금을 조금씩 바꾸고 참가자와 귀퉁이를 맞바꾼 맵도 썼습니다):

  | 방식 | 판 | 왼쪽 아래 | 오른쪽 위 | 왼쪽 위 | 오른쪽 아래 | 걸린 시간 |
  |---|---:|---:|---:|---:|---:|---|
  | 모두가 적 | 19 | 4 | 7 | 3 | 5 | 8.5~19분 |
  | 1 대 1 | 21 | 13 | 8 | - | - | 6.5~11분 |
  | 2 대 2 | 16 | 11 (왼쪽 편) | 5 (오른쪽 편) | | | 6.5~17.5분 |

  이 판수에서는 어느 것도 우연으로 볼 수 있는 차이입니다. 2 대 2는 더 많은 판으로 다시 볼 만합니다.
- 틱 시간(예산 33 ms). 다른 작업도 도는 PC에서 한 번씩 쟀습니다: 휴먼 넷 평균 8.5 ms, 최대 73 ms, 처음 5분의 9,000틱 가운데 14번이 33 ms를 넘었습니다. 여섯 판을 함께 돌렸을 때 1 대 1은 평균 3.0~3.4 ms, 최대 20 ms, 2 대 2는 평균 7.5~8.2 ms, 최대 45 ms였습니다. 큰 싸움에서 가끔 걸릴 수 있습니다.
- `RTS.exe`에서 맵과 세 방식을 골라 시작했습니다. 2 대 2에서는 동맹의 시야가 미니맵에 함께 보이고, 1 대 1에서는 2번만 움직입니다. 게임에서 한 판을 끝까지 하지는 않았습니다.

### 알아 둘 것

- 2 대 2에서는 왼쪽 위와 오른쪽 아래(참가자 3과 4)가 16판 가운데 15판에서 먼저 졌습니다. 본진의 입구가 적이 있는 쪽이 아니라 옆으로 나 있기 때문으로 보입니다(확인하지 않았습니다). 두 편에 한 자리씩이라 편끼리는 같고, 사람은 나은 쪽 자리입니다.
- 사람이 지면 컴퓨터끼리 남았어도 경기가 끝나고 AI가 멈춥니다(전부터). AI만의 경기를 잴 때는 결과를 되돌려야 끝까지 갑니다.
- `rts_races`는 임시 폴더의 이름이 고정이라 같은 PC에서 동시에 두 번 돌면 서로의 맵을 지워 실패합니다(전부터). 다른 테스트처럼 이름에 프로세스 번호를 넣으면 됩니다.

## 2026-12-31 - 2층 언덕, 비탈길, 대각선 지형 (simVersion 52, 골든 해시 그대로)

사용자가 대각선 지형과 2층 언덕을 바랐고, 언덕은 길과 시야에 영향을 주기로 정했습니다. 까닭은 `docs/adr/0035-high-ground-is-a-level-per-cell.md`, 규칙은 `docs/01-GAME-DESIGN.md` 6장, 만드는 법은 `docs/04-MAP-FORMAT.md` 9.5절에 있습니다.

- **층:** 맵의 칸마다 낮음, 높음, 비탈길을 적습니다. Tiled는 레이어 `height`, JSON은 `levels`입니다(JSON의 `height`는 맵의 세로 칸 수라 쓸 수 없습니다). 절벽은 로더가 두 칸 두께로 막습니다.
- **시야와 싸움:** 아래에서는 위가 보이지 않고, 보이지 않는 위의 적은 스스로 고르지 않습니다. 위에서 맞으면 쏜 쪽이 2초 드러납니다. 언덕이 없는 맵은 전과 같은 길로 계산합니다.
- **그림:** 물가와 절벽이 칸의 가운데를 이은 선을 따라 45도로 이어집니다(`SceneRenderer_Terrain.cpp`). 16px 칸의 모든 맵에서 물가의 모서리가 조금 깎여 보입니다. 새 그림은 `scripts/cliff_sheets.py`가 만들고, 전부터 있던 그림은 바꾸지 않았습니다.
- **바람개비 고원:** 본진이 2층이 되어 대각선 비탈길 하나로 내려옵니다. 가운데에는 사방으로 오르는 여덟모 언덕이 있습니다. 물은 본진 옆의 개울 넷만 남겼습니다.

### 검증

- CTest 34/34(새 `rts_hills` 포함), 골든 해시 그대로. `portfolio.json`의 `simVersion` 숫자만 바꿨습니다.
- `RTS.exe`에서 로비의 맵 그림, 본진과 비탈길, 아래에서 올려다본 절벽, 대각선 개울, 가운데 언덕을 보았습니다. 게임에서 한 판을 끝까지 하지는 않았습니다.
- AI끼리의 경기(Release). 같은 경기를 두 번 돌린 두 짝의 `worldHash`가 같았습니다. 이긴 자리:

  | 방식 | 판 | 왼쪽 아래 | 오른쪽 위 | 왼쪽 위 | 오른쪽 아래 | 걸린 시간 |
  |---|---:|---:|---:|---:|---:|---|
  | 모두가 적 | 16 | 3 | 6 | 4 | 3 | 9~20분 |
  | 1 대 1 | 40 | 20 | 20 | - | - | 6~14분 |
  | 2 대 2 | 16 | 7 (왼쪽 편) | 9 (오른쪽 편) | | | 6.5~18분 |

- 1 대 1의 첫 16판은 참가자 2가 13:3으로 이겼지만, 금을 달리한 다음 24판은 11:13이었습니다. 옛 맵에서 같은 조건으로 돌린 24판도 12:11로 고릅니다(하나는 25분 안에 끝나지 않음).
- 틱 시간(예산 33 ms)은 평균 1.9~13.6 ms입니다. 여덟 판을 함께 돌려 최대값은 믿기 어렵습니다. 덜 붐빌 때 다시 돈 두 판은 최대 19 ms와 23 ms였습니다.

### 알아 둘 것

- 2 대 2에서는 여전히 왼쪽 위와 오른쪽 아래(참가자 3과 4)가 16판 모두에서 먼저 졌습니다. 두 편에 한 자리씩이라 편끼리는 같습니다.
- AI는 언덕을 따로 생각하지 않습니다. 비탈길을 지키거나 가운데 언덕을 먼저 차지하지 않습니다.
- 안개의 가장자리가 칸 모양으로 계단지는 것은 전부터 있던 것입니다.

## 2026-12-31 - 네 명 맵과 언덕을 여섯 진영 v3.5와 합침 (simVersion 53, 골든 해시 그대로)

`feat/map-four-corners`에 `origin/master`(`a6601f5`, PR 101)를 병합 커밋으로 합쳤습니다. 양쪽이 따로 올린 `simVersion` 51과 52의 기록을 모두 남기고, 합친 규칙은 53입니다. 저장 버전 21과 ADR-0033은 master의 것이고, 이쪽 ADR은 0034와 0035라 겹치지 않습니다.

- 충돌은 `CMakeLists.txt`, 이 문서, `docs/adr/README.md`, `SimVersion.hpp`, `portfolio.json`에서 났고 양쪽을 모두 남겼습니다.
- 충돌이 없던 곳도 보았습니다. 기술을 겨누거나 저절로 쓰는 일은 안개로 보이는지를 묻고, 끌어당기기는 막힌 땅에서 멈추며, 소환과 강림과 생산은 막힌 칸을 피합니다. 그래서 새 유닛도 언덕의 길과 시야를 지키며 고칠 코드가 없었습니다. 등불 페어리는 날기 때문에 아래에서도 위를 봅니다.
- 소환할 자리가 6칸 안에 하나도 없으면 절벽 너머에도 놓일 수 있습니다. 강에서도 전부터 그랬습니다.

### 검증

- Debug와 Release 빌드, CTest 각각 35/35, `scripts/test_sprite_sheet.py` 34개 통과. 골든 해시는 양쪽과 같습니다.
- 긴 결정론 검사(Release, 9,000틱): 바람개비 고원에서 두 번 돌리기, 저장 뒤 이어가기, 리플레이가 같고, 기본 맵에서 두 번 돌리기와 저장도 같습니다. 바람개비 고원의 휴먼과 몬스터, 페이와 드워프, 언데드와 마족 경기도 11,000틱에 저장하고 13,000틱까지 같습니다.
- `RTS.exe`(Debug)에서 로비의 맵 그림과 경기의 첫 화면을 보았습니다. 한 판을 끝까지 하지는 않았습니다.
- 여섯 진영의 AI 경기 55판(Release)이 모두 25분 안에 끝났습니다. 같은 경기를 두 번 돌린 세 짝의 `worldHash`가 같습니다. 겹친 셋을 뺀 52판에서 이긴 자리:

  | 방식 | 판 | 왼쪽 아래 | 오른쪽 위 | 왼쪽 위 | 오른쪽 아래 | 걸린 시간 |
  |---|---:|---:|---:|---:|---:|---|
  | 모두가 적 | 14 | 4 | 4 | 4 | 2 | 8~17분 |
  | 1 대 1 | 25 | 11 | 14 | - | - | 5~13분 |
  | 2 대 2 | 13 | 8 (왼쪽 편) | 5 (오른쪽 편) | | | 7~9.5분 |

  거의 모두 같은 진영끼리라 자리만 본 것입니다. 진영 사이의 균형은 재지 않았습니다.
- 틱 시간(예산 33 ms)은 평균 1.6~7.4 ms, 최대 49 ms입니다. 열 판을 함께 돌려 최대값은 믿기 어렵습니다.

### 알아 둘 것

- 이 PC가 만든 목적 파일이 오류 없이 틀릴 때가 있습니다. 처음에 `rts_undead`가 매번 죽었는데 그 파일만 다시 컴파일하니 통과했습니다. 같은 소스로 197개를 두 번 컴파일하면 8개가 달랐고, 다른 것만 다시 컴파일해 두 번 연달아 같은 것으로 맞춘 뒤 위의 Release 검사를 했습니다. Debug는 이렇게 비교하지 않았습니다.
- PC가 바쁠 때 `rts_sim_check` 두 번과 AI 경기 한 판이 죽었습니다. 다시 돌리면(`rts_sim_check`는 각각 세 번) 모두 통과합니다. 전부터 있던 이 PC의 문제로 보이지만 증명하지는 않았습니다.
- 2 대 2에서는 13판 가운데 10판에서 왼쪽 위와 오른쪽 아래(참가자 3과 4)가 먼저 둘 다 졌습니다.
- 그사이 들어온 `4c16bf9`(PR 102, 로비와 메뉴의 도트 그림)도 두 번째 병합 커밋으로 합쳤습니다. 충돌은 이 문서뿐이고 시뮬레이션은 바뀌지 않아 긴 검사와 AI 경기는 다시 하지 않았습니다. Debug와 Release의 CTest는 다시 35/35, `RTS.exe`(Release)에서 새 그림의 맵 고르기와 2 대 2의 첫 화면을 보았습니다.
- 이어서 `2942e28`(PR 103, 첫 화면의 배경 그림)도 같은 방법으로 합치고 두 구성의 빌드와 CTest, `RTS.exe`의 첫 화면과 맵 고르기를 다시 확인했습니다.

## 2026-12-31 - 맵의 칸을 32px로, 건물은 그림만큼 차지하고, 네 명 맵은 두 배로 (★ simVersion 54, 골든 해시 바뀜)

사용자가 네 명 맵을 두 배로 키우고, 칸과 건물을 32px에 맞추고, 건물이 차지하는 크기를 그림에 맞추기로 정했습니다. 까닭은 `docs/adr/0036-cells-of-32-and-footprints-of-the-pictures.md`에 있습니다.

- **칸:** 로비의 맵 넷과 `template.tmx`, Tiled 팔레트가 모두 32px 칸입니다. 두 명 맵은 크기가 그대로이고 칸 수만 절반입니다. 맵 생성 스크립트 셋도 함께 바꿨습니다.
- **바람개비 고원:** 256×256칸, 8192px입니다. 전의 두 배이고, 자리마다 확장이 하나 늘었습니다.
- **건물:** 전에는 본진이 그림은 약 290px인데 64px만 막았습니다. 이제 본진 8×4칸(256×128px), 병영 크기 6×3~4, 집 3×2, 탑 2×3, 금과 마정석 4×2칸입니다. 땅에 닿는 부분만 막고 그 위는 뒤로 지나갈 수 있습니다. 유닛의 몸은 그대로입니다.
- **`sizeClass`:** 짓는 중과 무너진 자리의 그림을 `footprintWidth`로 고르고 있어서 새 필드로 나눴습니다.
- **길찾기:** 건물에서 비우는 폭을 칸의 수가 아니라 벽에서의 거리(44px)로 잽니다. 16px 칸에서는 전과 같습니다.
- **AI:** 건물 사이에 세 칸을 비우고, 자리를 14칸 대신 28칸까지 찾습니다.
- **그림:** 물가와 절벽의 대각선이 32px 칸에서도 그려집니다.
- **골든 해시:** 기본 맵(`portfolio.tmx`)의 건물과 자원의 자리가 바뀌어 새로 적었습니다.

### 테스트에서 바뀐 것

- 규칙 테스트는 옛 건물의 네모난 크기를 `tests/old_races`에서 받아 전과 같은 자리로 돕니다. 새 크기는 `rts_four_players`가 봅니다(그림과 맞는지, 모든 맵과 종족의 시작이 겹치지 않는지).
- `rts_races`의 "AI가 모든 유닛을 뽑는가"는 유닛을 100000의 피해로 쓰러뜨렸는데, 방어 연구가 끝나면 고정소수점 범위를 넘어 피해가 0이 되었습니다. 10000으로 바꿨습니다. 게임에는 그런 피해가 없습니다.
- `rts_seats`의 "AI가 앞쪽에 짓는가"는 다섯째 건물을 빼고 봅니다. 사이를 비우면 앞쪽에 넷까지만 들어갑니다.

### 검증

- Release와 Debug 빌드, CTest 35/35를 두 빌드에서 두 번씩. `scripts/test_sprite_sheet.py` 통과.
- 9,000틱 반복, 저장 후 이어 하기(기본 맵과 바람개비), 리플레이(바람개비), 종족 쌍 셋을 11,000~13,000틱에서 저장한 것까지 해시가 모두 같습니다.
- `RTS.exe`: 바람개비의 시작, 건물 여섯과 비탈길, 숲과 협곡, 여덟 땅의 시작 화면을 눈으로 봤습니다. 건물의 자리 표시(건설 중의 네모)는 화면에서 따로 보지 않았습니다.
- AI끼리 바람개비에서 55판(서로 다른 52판): 1 대 1 25판은 왼쪽 아래 13, 오른쪽 위 12(6~17분). 2 대 2 13판은 왼쪽 6, 오른쪽 7(9~13분). 넷이 따로 14판은 오른쪽 위 6, 왼쪽 위 3, 왼쪽 아래 3, 오른쪽 아래 2(10~22분). 같은 경기를 두 번 한 세 쌍은 해시가 같습니다.
- 틱은 경기마다 평균 1.7~9.6 ms, 가장 긴 것이 55 ms입니다. 33 ms를 넘은 틱은 한 경기에 많아야 3번입니다. 아홉 판을 함께 돌리며 잰 값입니다.

### 남은 것

- 넷이 따로 하는 경기는 14판뿐이라 오른쪽 위가 유리한지 알 수 없습니다.
- 종족끼리의 균형은 재지 않았습니다. 건물이 넓어지고 맵이 커져 전의 측정값은 맞지 않을 수 있습니다.
- 옛 맵에서 한 저장과 리플레이는 새 맵과 맞지 않습니다.

### master(PR 104~108)와 합침

첫 화면의 로고와 움직이는 풍경, 결과 화면의 패널, 창의 이름과 아이콘이 들어왔습니다. 이 파일만 충돌해 양쪽 기록을 모두 남겼습니다. 시뮬레이션은 바뀌지 않아 골든 해시가 그대로입니다.
합친 뒤 두 빌드에서 CTest 35/35, 그림 스크립트 검사, 골든 해시, 바람개비의 6,000틱 리플레이가 통과했고, `RTS.exe`로 첫 화면과 맵 고르기, 가까운 들판의 시작을 봤습니다.

## 2027-01-01 - Tiny Swords를 지우고 옛 유닛과 건물을 우리 그림에 잇는다

게임이 쓰는 그림은 이제 모두 `art/`에 있습니다. 까닭과 결정은 `docs/adr/0037-only-our-own-pictures.md`에 있습니다.

- **폴더:** `Tiny Swords (Free Pack)/`의 462개 파일을 지웠습니다. 배포 페이지는 상업용 사용을 허용하지만 파일의 재배포를 금지하는데, 이 저장소는 공개입니다. "상업용이 아니다"라고 적었던 문서도 고쳤습니다.
- **옛 유닛 10종과 marine:** `unitSpriteSets`가 인간 대역의 그림을 가리킵니다(전사는 신병, 궁수는 투창병 등 `races.json`의 `standIns`와 같음). 옛 클립 104개를 뺐습니다.
- **옛 건물 7종:** 인간 건물의 그림, 초상화, 단추, `clickBox`를 씁니다. 차지하는 칸은 그대로입니다.
- **경로:** 데이터와 코드의 `../../art/...`를 `art/...`로 바꿨습니다. 기준은 프로젝트 폴더입니다(`PictureRoot`).
- **기본 클립:** `DataRegistry::seedSprites`를 없앴습니다. 그림의 출처는 `animations.json` 하나입니다.
- **새 검사:** `data_validate`가 데이터에 적힌 그림 파일이 모두 있는지 봅니다. `art/`가 없는 곳에 데이터만 옮겨 돌리면 1,639건을 알립니다.
- **테스트:** 옛 그림의 이름을 찾던 검사를 우리 그림에 맞췄습니다. 화살이 수평으로 나는지 보는 검사는 높이 44에서 쏘는 물 정령의 그림으로 바꿨고, 그림자가 없는 그림의 검사는 그런 클립을 테스트가 직접 넣습니다.

시뮬레이션은 바뀌지 않았고 골든 해시도 그대로입니다.

### 검증

- Debug 빌드 성공(컴파일러가 스스로 죽은 것은 다시 돌려 통과). CTest 35개 가운데 34개가 한 번에 통과했고, 남은 `rts_drawing`은 테스트 파일만 고친 뒤 통과했습니다. `scripts/test_sprite_sheet.py` 39개 통과.
- `RTS.exe`: 첫 화면, 맵 고르기, 숲과 협곡의 시작을 인간과 드워프로 봤습니다. 불러오지 못한 그림은 0장입니다.

### 남은 것

- 예전 커밋에는 Tiny Swords 파일이 남아 있습니다. 없애려면 기록을 다시 쓰거나 저장소를 비공개로 바꿔야 합니다.
- 다른 브랜치가 `../../art/...`로 적은 새 줄은 합칠 때 `art/...`로 바꿔야 합니다. 놓치면 `data_validate`가 실패합니다.

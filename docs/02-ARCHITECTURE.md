# 02. 시스템 아키텍처

이 문서는 **코드가 어떻게 구성되어 있고 왜 그렇게 되어 있는가**를 설명합니다.
"이 코드가 어디 있나"는 [08. 소스 구조 지도](08-SOURCE-MAP.md), 시뮬레이션이 지켜야 할
계약은 [03. 결정론 규약](03-DETERMINISM.md)입니다.

`[현재]` = 지금 이렇게 되어 있음 · `[목표]` = 리팩터링 후 이렇게 될 것 · `[문제]` = 알려진 결함

---

## 1. 큰 그림

**입력은 자유 프레임, 시뮬레이션은 고정 틱, 렌더는 큐 소비.**
세 영역이 커맨드 버스와 렌더 큐로만 연결되어 서로의 내부를 모릅니다.

```
   OS 입력 (Win32)
        │  HUD가 마우스를 점유하면 게이팅
        ▼
   ┌─────────────────────────────────────────────┐
   │ Win32Window : 이벤트 → UICommand              │
   └────────────────┬────────────────────────────┘
                    │ UICommandBus
                    ▼
   ┌─────────────────────────────────────────────┐
   │ GameUIManager (UICommandRouter)              │
   │   화면 입력 해석 · 카메라 · 선택 · 빌드/생산 │
   │   결과를 LogicCommand 로 발행                │
   └────────────────┬────────────────────────────┘
                    │ LogicCommandBus
 ═══════════════════╪════════════════ 스레드 경계 ═══
                    ▼
   ┌──────── LogicThread (고정 30Hz) ────────────┐
   │ 1) bus 드레인 → LogicCommandRouter.dispatch  │
   │ 2) GameLogicManager.tick(1/30):              │
   │      Movement  (PathManager A*, 진형, 회피)  │
   │      Collision (유닛=원 / 구조물=사각)       │
   │      Combat    (상성 · 공격 FSM · 투사체)    │
   │      Economy / Tech  (비용 · 인구 · 선행조건)│
   │      FogOfWar / WorldRuntimeServices         │
   │      AI        (빌드오더 상태기계)           │
   │    GameWorld: EntityManager · 점유 그리드    │
   │               · fog · worldHash              │
   └────────────────┬────────────────────────────┘
                    │ syncWithWorld (모델 → ViewModel)
                    ▼
   ┌─────────────────────────────────────────────┐
   │ ViewModel[] → RenderQueue                    │
   │   DrawSprite/Rect/Circle/Text · DrawFog      │
   │   UpdateHud* · PlaySound                     │
   └────────────────┬────────────────────────────┘
                    ▼
   ┌─────────────────────────────────────────────┐
   │ InterforytaRenderManager : World / UI 분리  │
   │   + HudOverlay (Interforyta)               │
   └────────────────┬────────────────────────────┘
                    │ PlayCueCommand
                    ▼
              AudioCommandBus → AudioThread → SonorytaAudioManager
```

---

## 2. 스레드 모델

| 스레드 | 주기 | 역할 | 소유 데이터 |
|---|---|---|---|
| 메인 / 렌더 | 가변 (vsync) | 윈도우 이벤트, 렌더 큐 소비, HUD | 렌더 리소스, 텍스처 캐시 |
| **LogicThread** | 고정 30Hz | 시뮬레이션 전부 | `GameWorld` (write) |
| **AudioThread** | ~60Hz 폴링 | 사운드 재생 | `sonoryta::AudioEngine`, 클립 캐시, 보이스 |
| **axiontela::JobSystem** | on demand | A* 경로 계산 | 없음 (순수 계산) |

### 규칙

```text
1. GameWorld를 쓰는 것은 LogicThread 뿐이다. 다른 스레드는 읽기 락으로만 접근한다.
2. 락 소유는 씬(GameScene) 레벨에서 한다. 하위 매니저가 중첩 락을 잡지 않는다.
   -> 과거에 GameUIManager::render()가 이미 잡힌 shared_mutex를 재진입하려다
      렌더 스레드가 멈춘 적이 있다. 비재귀 락이므로 소유권을 한 곳에 둔다.
3. A* worker는 월드를 직접 읽지 않는다. 스냅샷된 그리드 질의만 받는다.
   결과 적용은 LogicThread에서 고정 순서로 한다.  ★ 결정론의 핵심
4. 오디오는 로직이 직접 재생하지 않는다.
   로직 -> RenderQueue(PlaySound) -> 렌더러 -> AudioCommandBus -> AudioThread
```

3번이 미묘합니다. A* 자체는 병렬로 돌려도 되지만, **결과를 월드에 적용하는 순서**는
반드시 고정이어야 합니다. 완료 순서대로 적용하면 스레드 스케줄링이 게임 결과를 바꿉니다.

---

## 3. 레이어

```
platform  ──▶  game  ──▶  core
```

의존은 단방향입니다. `core`는 창 · 그래픽 API 를 모릅니다 — 렌더링은 추상 `RenderQueue`로만
표현됩니다. 이 경계 덕분에 headless 테스트가 가능하고, 맵 에디터가 같은 렌더러를 재사용할 수 있습니다.

| 레이어 | 아는 것 | 모르는 것 |
|---|---|---|
| `core` | 게임 도메인, 시뮬레이션, 데이터 | 창, 그래픽 API, 입력 장치 |
| `game` | 씬 흐름, 게임 규칙 조립, UI 해석 | 구체 렌더러 |
| `platform` | Win32, Graphoryta, Interforyta, 파일 시스템 | 게임 규칙 |

**이 경계를 어기는 가장 흔한 실수**는 `core`에서 렌더링 편의를 위해 float 좌표나
스프라이트 경로를 다루는 것입니다. 스프라이트 키는 데이터이므로 `core`에 있어도 되지만,
텍스처 로딩과 draw call은 `platform`에만 있어야 합니다.

---

## 4. 커맨드 — 입력 추상화

### 세 종류의 버스

| 버스 | 생산자 | 소비자 | 내용 |
|---|---|---|---|
| `UICommandBus` | 윈도우 이벤트, HUD 버튼 | `GameUIManager` | 마우스/키/HUD 의도 |
| `LogicCommandBus` | `GameUIManager`, AI, (미래의) 스크립트 | `LogicThread` | Move/Attack/Build/Train/… |
| `AudioCommandBus` | 렌더러 | `AudioThread` | PlayCue/PlayMusic/SetVolume |

`CommandRouterBase<T>`가 타입별 핸들러를 `on<T>()`로 등록하고 `dispatch(cmd)`로 분배합니다.

### 왜 이렇게 하는가

```text
플레이어 의도 = 직렬화 가능한 커맨드
  -> 기록하면 리플레이
  -> 세이브에 넣으면 명령 큐 복원
  -> 네트워크로 보내면 lockstep 멀티플레이어
  -> 스크립트가 발행하면 트리거
```

**네 가지가 전부 한 지점에서 가능해집니다.** 이 프로젝트에서 가장 값진 구조이며,
새 기능을 넣을 때 "이걸 커맨드로 표현할 수 있나"를 먼저 물어야 하는 이유입니다.

### 트리거의 진입점 `[목표]`

Lua 스크립트가 월드를 직접 변경하지 않고 `LogicCommand`를 발행하게 만들면,
트리거가 만든 변화도 리플레이·해시·세이브를 자동으로 통과합니다. 상세는 [05](05-SCRIPTING.md).

---

## 5. 시뮬레이션 코어

### 5.1 고정 틱 루프

```text
[현재] src/core/thread/LogicThread.cpp
loop:
  while bus.tryPop(cmd): router.dispatch(*cmd)   // 도착한 명령을 즉시 적용
  logic->tick(dt)                                 // dt = 1/30 고정
  nextTick += tickInterval(logic->speedPercent()) // 게임 속도는 간격만 바꾼다. dt 는 그대로다
  sleep_until(nextTick)                           // 드리프트 보정
  if (2틱 이상 밀림) nextTick = now                // 폭주 방지 (틱을 버린다)
```

명령은 **틱 직전에** 적용되고, `tick()` 시작에서 `advanceTick()`로 카운터가 올라갑니다.

**`[문제]` 적용 시점이 도착 타이밍에 달려 있습니다.** UI 스레드가 명령을 발행한 시점과
로직 스레드가 드레인하는 시점의 경주에 따라 같은 입력이 틱 N 또는 N+1에 적용될 수 있습니다.
리플레이는 기록된 틱을 쓰므로 재생은 정확하지만, "라이브 플레이와 그 리플레이가 같다"가
구조적으로 보장되지는 않습니다.

### 5.2 목표 틱 루프 `[목표]`

```text
loop:
  while bus.tryPop(cmd):
      scheduled.insert(cmd->executeAtTick, cmd)   // 0 = 다음 틱
  advanceTick()
  for cmd in scheduled.take(currentTick):         // 틱 순, 같은 틱 내 (발행순, 슬롯) 안정 정렬
      router.dispatch(*cmd)

  // --- Phase 1: 의도 수집 (월드 읽기 전용) ---
  for system in systems: system->collect(world, intents)

  // --- Phase 2: 일괄 적용 ---
  resolve(intents)          // 데미지 합산 -> 사망 판정 -> 자원/인구 배분
  postTick()                // fog 갱신, 죽은 엔티티 정리, 해시 체크포인트

  sleep_until(nextTick)
```

두 가지가 바뀝니다.

```text
1. 명령에 실행 틱(executeAtTick)이 명시된다.       -> ADR-0009
   적용 시점이 스레드 경주가 아니라 명령의 필드로 결정된다.
   싱글플레이는 commandDelayTicks = 0 이므로 체감 지연이 없다.
   lockstep은 이 값만 2~6으로 올리면 된다.

2. 틱이 의도 수집 / 일괄 적용 2단계가 된다.        -> ADR-0008
   현재는 Unit::updateAttack 안에서 target->takeDamage()를 즉시 호출한다.
   그래서 같은 틱에 서로를 죽일 만큼 때려도 먼저 tick된 쪽만 이긴다
   = 먼저 생성된 유닛(낮은 EntityId)이 항상 이긴다.
   2단계로 바꾸면 상호 격추가 성립하고, 순회 순서가 게임 규칙에서 분리된다.
```

2번은 **이미 코드 안에 부분적으로 존재하는 패턴**입니다.
`ProductionSystem::PendingSpawn`이 "순회 중 스폰하면 컨테이너가 무효화되므로
버퍼에 쌓았다가 나중에 flush"하고 있습니다. 그것을 전투·경제로 일반화하는 것입니다.

### 5.3 GameWorld — 시뮬레이션 상태의 단일 소유자

```text
- EntityManager + EntityId(index + generation)
    슬롯 재사용 시 generation이 올라가 옛 핸들이 무효화된다.
- 구조물 점유 그리드 (footprint 캐시, 충돌 변경 시 재구성)
    isCellOccupied가 O(1). collisionVersion으로 A* 캐시를 무효화한다.
- 유닛 점유 그리드 (동적 장애물 질의 O(1))
    과거에 매 질의마다 전체 엔티티를 선형 탐색해 256x256 맵에서 틱이 3초 넘게 멈춘 적이 있다.
- FogOfWar (로컬 플레이어 시야) + 시야원 목록 (부드러운 fog 렌더용)
- 플레이어별 자원 상태 (unordered_map<int, PlayerResourceState>)
- 투사체 풀
- worldHash()
```

### 5.4 모델 `[현재]`

```
IElement → IGameElement → Unit / Building / ResourceNode / Projectile
```

`IGameElement`가 tick·상태·팀·EntityId를 정의하고, 각 모델이 자기 상태 기계를 가집니다.

**`[문제]` 이 인터페이스는 너무 뚱뚱합니다.** `moveTo`, `patrol`, `attack`, `gather`,
`build`, `cast`, `tryGather`, `resourceType`을 전부 선언해서 모든 파생 클래스가 떠안습니다.
결과가 코드에 드러나 있습니다 — `Unit`에 `build(int, const Vector2D&) override {}`와
`cast(int, const Vector2D&) override {}`가 빈 구현으로 있고, `ResourceNode`는 `attack()`과
`patrol()`을 억지로 구현합니다.

**`[문제]` `Unit`이 God 객체입니다.** 멤버가 40개 넘고 이동·전투·채집·건설·순찰·명령 큐·
스탯·주입된 콜백이 한 클래스에 섞여 있습니다. Warrior 인스턴스도 `WorkerGatherState`를
들고 다닙니다.

### 5.5 목표 구조 `[목표]`

```text
Unit (셸: EntityId, team, position, hp, action, staticData 참조)
 ├─ MovementComponent   path, gridPath, moveTarget, finalTargetWorld, moveSpeed
 ├─ CombatComponent     attackPhase, timer, targetId, weapon/armor, splash, domain
 ├─ GatherComponent     채집 상태                      (optional)
 ├─ BuildComponent      건설 대상, 건설 속도            (optional)
 ├─ OrderComponent      명령 큐, patrol / attackMove 상태
 └─ VisionComponent     sightRange
```

`std::optional<T>`로 보유합니다. **컴포넌트의 유무 = 능력의 유무**이고,
어떤 컴포넌트를 갖는지는 데이터가 정합니다([06](06-DATA-SCHEMA.md)).

인터페이스도 함께 쪼갭니다.

```text
IGameElement  tick, position, hp, team, entityId, state   (모두가 갖는 것)
IDamageable   takeDamage, armorType, attackHitRadius, bodyHalfExtents
IMovable      moveTo, stop, holdPosition, patrol
IAttacker     attack, attackMove, canAttackTarget
IGatherable   tryGather, resourceType                      (ResourceNode)
IProducer / IDropOff                                        (Building)
```

**전면 ECS(SoA 컴포넌트 배열 + 쿼리)는 채택하지 않습니다.** 근거는 [ADR-0003](adr/0003-composition-not-ecs.md).

---

## 6. 이동 · 길찾기 · 충돌

### PathManager (A*)

`IGridQuery` 위에서 동작합니다 — 정적 벽 / 동적 점유 / 이동 비용을 질의로 추상화합니다.
`collisionVersion`이 바뀌면 캐시를 무효화합니다.

```text
- 신규 요청과 주기적 재계획(replan)에 각각 별도의 틱당 예산이 있다.
- 예산을 넘는 요청은 다음 틱으로 밀린다.  ★ 한 틱이 길어지는 것을 막는 장치
- 독립적인 계산은 `axiontela::JobSystem`에 분산하되, 적용 순서는 고정한다.
- 탐색 한 번이 맵 전체를 훑을 수 있다. 그래서 요청 하나에 후보 목적지를 바꿔 가며 되풀이하지 않는다.
```

서 있는(유휴 · 홀드) 유닛은 몸 크기로 피합니다. `MovementSystem`이 경로를 계산하는 틱마다 몸이 겹치는 칸(`crowdedCells`)을 표시하고,
`PathOptions::avoid`로 넘깁니다. 막는 것이 아니라 한 칸에 타일 100개만큼 비싸게 치므로, 다른 길이 없으면 그쪽으로 가서 기다립니다.
이 표시는 유닛이 움직일 때마다 바뀌므로 이런 탐색은 캐시하지 않습니다. 명령을 받고 경로를 기다리는 유닛은 곧 떠나므로 표시하지 않습니다.

목적지에 설 수 없으면(건물 안, 서 있는 유닛의 몸과 겹치는 곳, 물 건너) `MovementSystem`이 걸어서 갈 수 있는 땅(`GameWorld::terrainRegion`)에서
가장 가까운 빈칸을 먼저 고릅니다. 그래도 길이 없으면 유닛에게 둘러싸였거나 건물이 길을 막은 것입니다. 이때는 유닛을 빼고
`GridSearch`로 한 번 더 찾아, 갈 수 있는 데까지 갑니다.

### MovementSystem

경로 추종, 진형(formation) 목표, 지역 회피, 도착/우회 처리를 담당합니다.
이동은 충돌이 수용하기 전까지 *speculative*입니다.

주기적 재계획(`kRepathInterval`)이 있어서 이동 중 세계가 변해도 경로가 적응합니다.

**`[문제]` 이동 로직이 `Unit::updateMove()`와 `MovementSystem` 양쪽에 나뉘어 있습니다.**
컴포넌트화하면서 "데이터는 컴포넌트, 로직은 시스템"으로 정리해야 합니다.

### CollisionSystem — 형태 이원화

```text
유닛       = 원 (collisionRadius)     -> 유닛끼리 분리(separation)
건물·자원  = 사각 footprint            -> 원-AABB 판정
```

건물을 사각으로 다루는 이유는 **길찾기 점유와 같은 형태**를 쓰기 위해서입니다.
길찾기는 격자, 충돌은 원으로 하면 "A*는 지나갈 수 있다고 했는데 충돌이 막는" 상황이 생깁니다.

구조물에 중심이 박힌 유닛은 최소 침투 축으로 밀어냅니다. 채집·건설 일꾼은 가장자리 접근이 허용됩니다.
`PathManager`는 구조물에서 몸 크기만큼 떨어진 길만 주므로, 일꾼의 길은 `WorkRoutePlanner`가 따로 찾습니다.
길 위의 일꾼은 유닛 분리에서 빠집니다.

구조물에 그보다 가까이 선 유닛의 길은 시작할 칸이 없습니다. 이동과 공격 경로는 `findWayOut`이 고른 트인 칸에서 시작하고, 유닛은 거기까지
곧게 걷습니다. 그동안은 충돌 검사도 구조물 안으로 들어가는 걸음만 막습니다(`findMoveBlocker`와 `canApplyUnitSeparationTo`의 `from`).

---

## 7. 렌더링

**모델은 그리지 않습니다.** `ViewModel`이 모델을 관찰해 `RenderQueue`에 `RenderCommand`를 쌓고,
렌더러가 그것을 소비합니다.

```text
RenderCommand (variant)
  DrawSprite / DrawRect / DrawCircle / DrawText   월드 또는 UI
  DrawShadow                                       그림자가 없는 시트의 유닛 발밑
  DrawTerrain                                      막힌 칸. 맵이 바뀔 때만 다시 만들어 매 프레임 공유
  DrawFog                                          타일 상태 + 월드 좌표 시야원
  UpdateHudResources / UpdateHudSelection / UpdateMinimap / UpdateHudCursor
  PlaySound
```

렌더러는 큐에 있는 차례대로 그립니다. 그래서 `GameUIManager::render`가 끝날 때 레이어와 `zOrder`로 정렬합니다.
번호가 같으면 넣은 차례를 지킵니다.

```text
-100 막힌 칸   -5 그을음   4 집결선, 건물·자원의 선택 원   5 건물·자원   6 건물의 불, 오라   7 그림자   9 유닛의 선택 원   10 유닛
  11 투사체   12·13 건물의 막대   20 비행 유닛의 선택 원   21 비행 유닛   22 하늘로 가거나 하늘에서 온 투사체
  50 건설 위치   85 불꽃·먼지   90 깃발   100 안개
```

`InterforytaRenderManager`가 큐를 두 번 순회합니다.

```text
World 레이어  카메라 뷰 적용, 스프라이트시트 프레임 애니메이션, flipX
UI 레이어     스크린 좌표, HUD 위에 커서
```

### 7.1 틱 간 보간

시뮬레이션은 30Hz인데 화면은 60~144Hz입니다. 틱 상태를 그대로 그리면 **초당 30번만
위치가 갱신되어 미세한 끊김**으로 보입니다. 업계 표준 해법은 렌더가 이전 틱과 현재 틱
사이를 보간하는 것입니다.

```text
alpha = (now - lastTickTime) / tickInterval      // 0.0 ~ 1.0
renderPos = lerp(prevTickPos, currTickPos, alpha)
```

`ViewModel`이 이 보간의 자연스러운 자리입니다 — 모델에서 이전/현재 위치를 받아
렌더 좌표를 만듭니다.

**철칙: 보간 결과는 시뮬레이션으로 되돌아가지 않습니다.** 보간은 표현(presentation)
계층에서만 존재하며, 어떤 게임 규칙도 보간된 위치를 보지 않습니다.
이 경계가 무너지면 프레임레이트가 게임 결과를 바꿉니다.

**구현됨** (2026-09-21). 유닛과 투사체에 적용했습니다. 건물·자원은 움직이지 않습니다.

```text
core/viewmodel/ViewSyncContext.hpp   { tick, tickAlpha } — 표현 계층 전용
core/viewmodel/TickInterpolator.hpp  스냅샷 한 쌍 + 보간 + 순간이동 스냅.
                                     움직이는 것을 그리는 ViewModel 이 공유한다.
UnitViewModel / ProjectileViewModel  TickInterpolator 를 하나씩 들고 있다
GameUIManager::update()              벽시계를 읽어 tickAlpha 를 만든다
```

**보간 규칙을 한 헤더에 모았습니다.** 유닛과 투사체가 각자 구현하면 순간이동
임계값이나 스냅샷 시점 같은 규칙이 조용히 어긋납니다. 어긋나도 화면은 그럴싸하게
나오므로 발견이 늦습니다.

설계에서 지킨 네 가지:

```text
1. 시뮬레이션 코드를 한 줄도 건드리지 않았다.
   GameWorld · Unit::tick · worldHash 에 변경 없음 -> 골든 해시가 바뀔 수 없다.

2. 벽시계는 GameUIManager 에서만 읽는다.
   시뮬레이션은 kFixedDeltaSeconds 만 쓴다 (03-DETERMINISM D1).
   ViewSyncContext 는 core/viewmodel 밖으로 나가지 않는다.

3. 스냅샷은 틱이 바뀔 때만 밀어 넣는다.
   update() 는 프레임마다 불리므로, 프레임마다 밀면 prev/curr 가 같은 틱의 값이
   되어 보간할 간격이 사라진다. ctx.tick 변화가 유일한 트리거다.

4. 틱 간격은 고정값이 아니라 측정값을 쓴다.
   게임 속도(7.2)가 틱 간격을 바꾸기 때문이다. dt 는 영원히 고정이고 간격만 변한다.
   지수 평활 + 클램프로 프레임 튐을 흡수한다.
```

**순간이동은 보간하지 않습니다.** 스폰·세이브 복원·리플레이 되감기는 한 틱에 먼
거리를 움직입니다. 그대로 보간하면 유닛이 화면을 가로질러 미끄러집니다. 한 틱
이동 한계(`moveSpeed * dt` 의 4배 + 여유)를 넘으면 `prev` 를 `curr` 로 스냅합니다.

**렌더는 한 틱 뒤를 따라갑니다.** `alpha = 0` 일 때 이전 틱 위치를 그리므로
최대 33ms 의 표시 지연이 생깁니다. 보간의 정상 동작이며, 끊김을 없애는 대가입니다.
입력 반응성에는 영향이 없습니다 — 명령은 즉시 로직 스레드로 갑니다.

### 7.2 게임 속도 `[목표]`

게임 속도(느리게/보통/빠르게)는 **`dt`를 바꾸는 것이 아니라 틱을 얼마나 자주 실행하는지**로
구현합니다.

```text
X  dt를 1/30에서 1/20으로 바꾼다        -> 결정론 파괴. 같은 틱 수열이 다른 결과를 낸다.
O  벽시계 기준 틱 간격을 33ms에서 50ms로 -> 틱 수열은 동일. 진행이 느려질 뿐.
```

`dt`는 영원히 `kFixedDeltaSeconds`입니다. 속도 설정은 `LogicThread`의 `sleep_until`
간격만 바꿉니다. 그래서 다른 속도로 기록한 리플레이를 어떤 속도로도 재생할 수 있습니다.

### 막힌 지형 렌더

막힌 칸은 물 타일로 그리고, 물에 닿은 통행 가능 칸에 잔디 가장자리 그림을 얹습니다. 맵 타일(16 · 32 · 64px)과 그림
타일(64px)의 크기가 다르므로 **맵 칸 단위로 배치하고 그림에서는 필요한 만큼만 잘라 씁니다.** 미니맵에도 같은 칸을 물색으로 칠합니다.
미탐색 칸은 물이어도 땅과 같은 색입니다.

막힌 칸은 맵을 읽을 때만 바뀝니다. `GameUIManager::syncTerrain` 이 `GameWorld::terrainRevision` 이 달라졌을 때만
`TerrainGrid` 를 새로 만들고, 렌더 명령은 그것을 `shared_ptr` 로 가리킵니다. 물과 벽을 구분하는 정보는 맵에 없어서 모두 물로 보입니다.

### 전장의 안개 렌더

타일 격자로 그리면 계단 현상이 생기므로, 오프스크린 `RenderTexture`에 shroud를 그린 뒤
시야원을 reveal 블렌드로 뚫습니다(불투명 코어 + 페더링된 가장자리). **게임플레이는 여전히
타일 해상도**이고 시각적 경계만 부드럽습니다.

### HUD

`HudOverlay`(Interforyta)가 자원 패널, 컨텍스트 명령 카드, 빌드 메뉴/생산 리스트,
다중 선택 초상화 그리드, 인터랙티브 미니맵을 그립니다.

패널별 그리기 도우미는 `HudWidgets`, 입력과 패널 구성은 `HudOverlay`에 있습니다.

---

## 8. 씬과 DI

```text
LobbyScene -> GameScene
```

`SceneManager`가 전환을 담당하고, `DIContainer`가 씬 스코프의 객체 수명을 관리합니다.
씬이 바뀌면 스코프가 해체되므로, 씬을 넘어가야 하는 값은 `SessionContext`(프로세스 전역)에
둡니다 — 현재는 "로비가 지정한 재생할 리플레이 경로", 리플레이 저장 폴더, 플레이어의 설정(`UserSettings`)입니다.

**`[목표]`** 여기에 "선택된 맵 패키지"와 "로비 슬롯 설정"이 추가됩니다.

---

## 9. 알려진 구조적 문제

정직하게 적어둡니다. 이 목록이 [12. 로드맵](12-ROADMAP.md)의 입력입니다.

| # | 문제 | 근거 | 영향 |
|---|---|---|---|
| A1 | 자원의 타입이 C++ enum | `ResourceNode::ResourceType { Gold, Mana }`. 유닛과 건물은 2026-12-26에 문자열 id로 바꿨다 | 맵/데이터가 새 자원을 추가할 수 없음 |
| A2 | 맵이 팀 · 색 · 조작 주체를 정의하지 못함 | 슬롯(`PlayerSlot`)과 동맹은 있으나 `MatchConfig`에서만 정한다. 맵은 번호와 시작 자원만 준다 | 맵별 팀 구성 불가 |
| A3 | 지형 레이어 미배선 | `TileMapSoA`는 선언만, 로더가 안 채움. `TileStaticData`는 죽은 스텁 | 맵이 지형을 정의 못 함 |
| A4 | 승패·AI 하드코딩 | `MatchRules`, `AiController`의 빌드오더 상태 | 맵별 목표 불가 |
| A5 | ~~규칙이 한 파일에~~ | 해결: `game/game/systems/` 로 분리 ([ADR-0013](adr/0013-merge-diverged-lines.md)). 2단계 틱은 남음 | — |
| A6 | 모델이 God 객체 | 5.4절 | 능력이 타입에 고정됨. A1과 같은 뿌리 |
| A7 | float 잔재 | 충돌 push, 사거리, 추격, 투사체 | 기기 간 재현성 없음 ([03](03-DETERMINISM.md)) |

### 죽은 코드 (제거 대상)

```text
core/ecs/Registry.hpp          미사용. unordered_map 기반이라 순회 순서가 비결정적.
core/ecs/Entity.hpp            위와 한 쌍. 미사용.
core/entity/UnitEntity.hpp     존재하지 않는 경로를 참조 -> 컴파일 불가. 빌드에서 빠져 있음.
core/entity/BuildingEntity.hpp 동상.
core/entity/TileInstance.hpp   동상.
```

유지 대상은 `core/ecs/EntityId.hpp`와 `EntityManager.hpp`입니다. 이 둘은 실제로 쓰이고 잘 동작합니다.

---

## 10. 목표 아키텍처

리팩터링이 끝났을 때의 모습입니다.

```text
core/
  ecs/         EntityId, EntityManager
  component/   Movement, Combat, Gather, Build, Order, Vision,
               Production, Construction          ← 상태만, 로직 없음
  model/       Unit / Building / ResourceNode = 컴포넌트 보유자 (얇은 셸)
  rules/       MovementSystem, CombatSystem, EconomySystem,
               ProductionSystem, ConstructionSystem, OrderSystem
                                                  ← 로직은 전부 여기
  data/        TypeId, DataRegistry, *StaticData (컴포넌트 목록 포함)
  map/         MapPackage, MapData, TileMapSoA, FogOfWar
  script/      ScriptVm, ScriptApi, ScriptState
game/
  game/        GameLogicManager = 시스템 조립 + 명령 라우팅만 (목표 20 KB 이하)
  scenario/    ScenarioController (승패 프리셋 + 트리거 실행)
  ai/          AiController (프로필 데이터 기반)
  editor/      맵 에디터 씬
platform/
  win32/       창 / 입력
  interforyta/ 렌더 / HUD
  sonoryta/    오디오
```

핵심 규칙: **시스템은 서로를 직접 호출하지 않고 틱 내 고정 순서로 실행됩니다.**
현재 `tick()`의 실행 순서가 곧 결정론의 일부이므로, 분해하면서 순서를 바꾸면 해시가 바뀝니다.

---

## 11. 다른 RTS 엔진과의 비교

2026-09 기준으로 알려진 RTS 엔진·문헌과 대조한 결과입니다.
목적은 "우리가 이미 맞게 하고 있는 것"과 "검증된 관행 중 빠진 것"을 가르는 것입니다.

### 11.1 이미 정석과 일치하는 것

| 관행 | 출처 | 우리 상태 |
|---|---|---|
| 고정 틱 결정론 시뮬레이션 | Age of Empires, StarCraft II (16~22.4Hz) | ✅ 30Hz |
| 상태가 아니라 **명령**을 기록·전송 | AoE "1500 Archers" | ✅ `LogicCommand` + `ReplayLog` |
| 리플레이 = 명령 로그 (상태 스냅샷 아님) | 업계 공통 권고 | ✅ |
| 월드 체크섬으로 desync 검출 | AoE | ✅ `worldHash`, 30틱 체크포인트 |
| 시뮬레이션 단일 스레드 | 결정론 권고 | ✅ `LogicThread` |
| 시뮬레이션 / 렌더 완전 분리, headless 실행 | OpenRA (`NullRenderer`) | ✅ `RenderQueue` + smoke 타깃 |
| 데이터 주도 룰셋으로 모드 지원 | OpenRA mods | 🔶 부분 — 유닛과 건물은 된다. 자원은 enum이 막고 있음 |
| 컴포지션(액터 + 트레이트) 모델 | OpenRA `TraitInfo` | 🔶 계획 (ADR-0003) |
| 난수 없음 / 시드 동기화 | AoE | ✅ RNG 미사용 |

**OpenRA의 액터 + 트레이트 모델이 ADR-0003·0004의 방향과 같습니다.**
문자열 id로 식별되는 액터에 트레이트를 붙이고 규칙 파일이 구성을 정하는 구조는
우리가 가려는 `TypeId` + 컴포넌트 + 룰셋 오버레이와 같은 것입니다.
검증된 길이라는 뜻입니다.

### 11.2 검증된 관행 중 빠져 있던 것

| 빠진 것 | 왜 중요한가 | 결정 |
|---|---|---|
| **명령 실행 틱 명시** | AoE는 turn 1000의 명령을 turn 1002에 실행. 적용 시점이 도착 타이밍과 무관해야 한다 | [ADR-0009](adr/0009-command-execution-tick.md) |
| **틱 2단계 (의도/적용)** | 현재는 순회 순서가 교전 결과를 정한다. 먼저 생성된 유닛이 항상 이긴다 | [ADR-0008](adr/0008-two-phase-tick.md) |
| **렌더 보간** | 30Hz를 그대로 그리면 고주사율 화면에서 끊겨 보인다 | 7.1절 — 2026-09-21 구현 |
| **게임 속도 = 페이싱** | `dt`를 바꾸면 결정론이 깨진다. 틱 간격만 바꿔야 한다 | 7.2절 |
| **그룹 경로 공유 / 계층적 A\*** | 50기에게 같은 목적지를 주면 A\*를 50번 돈다 | [ADR-0010](adr/0010-pathfinding-strategy.md) |
| **시뮬레이션 버전** | 규칙이 바뀌면 옛 리플레이가 divergence를 낸다. 엔진 버전과 별개로 기록해야 한다 | [03. 결정론](03-DETERMINISM.md) 6장 |

### 11.3 검토했지만 채택하지 않은 것

| 관행 | 어디서 쓰나 | 기각 사유 |
|---|---|---|
| 전면 ECS (SoA + 쿼리) | 대규모 시뮬레이션 | 규모 불일치(수백). 결정론 재검증 비용. [ADR-0003](adr/0003-composition-not-ecs.md) |
| 플로우 필드 길찾기 | 다수 에이전트 → 단일 목적지 | 목적지가 여럿이면 이득 소멸, 포메이션 정밀도 문제. [ADR-0010](adr/0010-pathfinding-strategy.md) |
| Navmesh | FPS / 오픈월드 | 동적 장애물 재삼각분할 비용, 격자 자산 폐기, 부동소수 기하 | 
| 틱마다 순회 순서 셔플 | 일부 상용 RTS | 편향을 희석할 뿐 제거 못 함. 시뮬레이션에 난수를 들임. [ADR-0008](adr/0008-two-phase-tick.md) 대안 B |
| Speed Control (네트워크 적응 틱) | AoE 멀티플레이어 | 싱글플레이에는 불필요. lockstep을 할 때 재검토 |

### 11.4 남는 정직한 격차

```text
- float 기반 충돌·사거리·투사체 -> 기기 간 bit-determinism 없음 (ADR-0006, 의도된 유보)
- AI가 빌드오더 상태기계 -> 영향력 맵(influence map) 같은 표준 기법 미적용
- 업그레이드/연구 콘텐츠 부재 -> 검증기 뼈대만 존재
```

AI의 영향력 맵은 [01. 게임 디자인](01-GAME-DESIGN.md) 9장의 AI 프로필이
데이터로 빠진 뒤에 검토합니다. 지금 넣으면 하드코딩 위에 하드코딩을 얹게 됩니다.

### 참고 문헌

- [1500 Archers on a 28.8: Network Programming in Age of Empires and Beyond](https://www.gamedeveloper.com/programming/1500-archers-on-a-28-8-network-programming-in-age-of-empires-and-beyond) — 턴 스케줄링, 결정론, 체크섬 desync 검출
- [Real-time strategy games — what makes them tick?](https://medium.com/adequatesource/real-time-strategy-games-what-makes-them-tick-4ac36bd3de95) — SC2 틱레이트, 명령 전송, 렌더 보간, 시뮬레이터 버전 분리
- [OpenRA — Delft Students on Software Architecture](https://delftswa.github.io/chapters/openra/) — 액터/트레이트 모델, NullRenderer, 모드 데이터 로딩
- [RTS Pathfinding 1 – Flowfields (jdxdev)](https://www.jdxdev.com/blog/2020/05/03/flowfields/) — 플로우 필드 구현 후 A\*로 회귀한 사례

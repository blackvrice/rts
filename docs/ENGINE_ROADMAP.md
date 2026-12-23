# Engine Roadmap — 맵 주도 RTS 엔진으로의 전환

> 목표: **RTS 프로그램은 엔진이 되고, 맵이 게임을 정의한다.**
> 프로그램이 소유하는 것은 HUD·입력·명령·시뮬레이션 규칙이며,
> 무엇을 시뮬레이션할지(지형·자원·유닛 구성·플레이어·승패·이벤트)는 전부 맵 패키지에서 온다.
>
> 1차 출시 범위: **싱글 스커미시 + 내장 맵 에디터 + Steam 워크샵**
> 맵 포맷: [`MAP_FORMAT_SPEC.md`](MAP_FORMAT_SPEC.md) · 현행 구조: [`ARCHITECTURE.md`](ARCHITECTURE.md)

---

## 1. 현재 위치

좋은 소식은 **이미 절반은 엔진 구조**라는 겁니다. 다음은 그대로 자산입니다.

```text
- 입력 → LogicCommand → 단일 Router → 고정 30Hz 틱     (트리거/네트워크의 진입점이 이미 하나)
- 로직 ↔ 렌더 완전 분리 (RenderQueue)                  (에디터가 같은 렌더러를 재사용 가능)
- EntityId(index+generation)                          (트리거가 엔티티를 안전하게 참조 가능)
- DataRegistry JSON 오버레이                           (룰셋 오버레이의 원형이 이미 있음)
- WorldHash + Replay + Save/Load                       (결정론 회귀를 잡는 장치가 이미 있음)
- CTest headless smoke                                 (마이그레이션 합격 기준으로 쓸 수 있음)
```

나쁜 소식은 **"맵이 정의한다"를 막는 지점이 구조 깊숙이 박혀 있다**는 것입니다.

### 1.1 엔진화를 막는 6가지

| # | 문제 | 근거 | 영향 |
|---|---|---|---|
| **B1** | 타입이 C++ enum | `core/model/UnitType.hpp`: `enum class UnitType { Marine, Warrior, Archer, Worker }`. `DataRegistry`의 맵들이 전부 enum 키. | 맵이 유닛/건물을 **추가**할 수 없음. 문자열 id는 enum으로 가는 별칭일 뿐. |
| **B2** | 맵 스키마가 2인 고정 | `MapData`에 `playerGold/playerWood/enemyGold/enemyWood`. `GameLogicManager::m_lastResourceLog[3]`. | 3인 이상 맵, 팀 구성, 슬롯 설정 불가. |
| **B3** | 지형 레이어가 없음 | `MapData`는 `blockedTiles`만 보유. `TileMapSoA`는 선언만 있고 로더가 안 채움. `TileStaticData`는 미정의 `ResourceId`를 참조하는 죽은 스텁. | 맵이 타일맵(지형 종류·이동비용·시야차단)을 정의할 수 없음. |
| **B4** | 승패·AI가 하드코딩 | `checkVictoryDefeat()`, `findTownHall()`, `countTownHalls()`, `AiBuildOrderState{Opening, BuildBarracks, ...}` | 맵마다 다른 목표/시나리오가 불가능. AI가 `barracks`라는 특정 id를 안다. |
| **B5** | 규칙이 한 파일에 뭉쳐 있음 | `src/game/game/GameLogicManager.cpp` **105 KB**, `GameUIManager.cpp` 54 KB, `SfmlHudOverlay.cpp` 59 KB | 트리거 훅을 끼울 자리가 없음. 지금 상태에서 Lua를 얹으면 더 굳어짐. |
| **B6** | 모델이 상속 기반 God 객체 | `IGameElement`가 move/attack/gather/build/cast를 전부 선언 → `Unit`에 `build(){}`·`cast(){}` 빈 override, `ResourceNode`가 `attack()`을 강제 구현. `Unit`은 멤버 40+개로 이동·전투·채집·건설·순찰 상태를 모두 보유(Warrior도 `WorkerGatherState`를 들고 다님). | 능력이 타입에 고정되어 데이터가 유닛을 정의할 수 없음. **B1과 같은 뿌리**. |

**B1·B5·B6이 임계 경로입니다.** 그리고 B1과 B6은 사실상 같은 작업의 양면입니다 —
`unitType() == UnitType::Worker`를 지우려면 그 자리를 "이 유닛이 채집 **능력**을 가졌는가"가 대신해야 하고,
그게 곧 컴포넌트의 유무입니다. 따로 진행하면 같은 파일을 두 번 고치게 되므로 하나의 트랙으로 묶습니다.

### 1.2 이미 버려진 ECS 시도 (제거 대상)

```text
core/ecs/Registry.hpp        컴포넌트 레지스트리. 미사용.
                             unordered_map<Entity,T> 기반 -> 순회 순서 비결정적. 그대로 쓰면 안 됨.
core/ecs/Entity.hpp          위와 한 쌍. 미사용.
core/entity/UnitEntity.hpp   2025-12 flyweight 스케치. unit::UnitStaticData / core::Vector2D 등
core/entity/BuildingEntity.hpp   존재하지 않는 경로를 참조 -> 컴파일 불가. 빌드에서 빠져 있음.
core/entity/TileInstance.hpp     동상.
core/prototype/UnitPrototypeLoader.hpp   사용 여부 확인 후 판단.
```

남겨두면 "이미 ECS가 있다"는 착각을 만듭니다. 리팩터링 첫 커밋에서 제거합니다.
유지할 것은 `core/ecs/EntityId.hpp`와 `EntityManager.hpp`뿐입니다 — 이 둘은 실제로 쓰이고 잘 동작합니다.

### 1.3 Lua를 선택했을 때 생기는 새 리스크

이 프로젝트의 핵심 자산은 **결정론 + 리플레이 + WorldHash**입니다. Lua는 기본값 그대로 쓰면 이걸 전부 깹니다.

```text
- pairs()의 순회 순서는 해시 주소 의존 → 실행마다, 빌드마다 다름
- Lua number는 기본 double → 스크립트가 만든 좌표가 부동소수로 시뮬레이션에 유입
- math.random은 VM 전역 상태 → 리플레이 재현 불가
- 클로저/업밸류에 담긴 상태는 세이브에 안 들어감 → Save/Load 후 시나리오가 어긋남
- io/os/require → 워크샵 맵이 곧 임의 코드 실행
```

그래서 Lua 자체를 쓰되 **"결정론 계약"을 언어 수준에서 강제**합니다(4장). 이 계약을 지금 세워두면
나중에 lockstep 멀티플레이어로 갈 길이 열려 있고, 어기면 영구히 닫힙니다.

---

## 2. 단계 계획

각 Phase는 **끝나면 게임이 여전히 돌아가야 합니다**. 빅뱅 리팩터링은 하지 않습니다.

```text
Phase 0  기준선 + 안전망        코드 안 건드림. 이후 모든 단계를 검증할 장치를 먼저 만든다.
Phase 1  리팩터링 트랙 A (B1·B6) 죽은 코드 제거 -> 특성화 조사 -> 능력 질의 치환
                                 -> 컴포넌트 추출 -> TypeId 전환 -> enum 제거
Phase 2  맵 패키지 + 지형 (B2·B3)
Phase 3  리팩터링 트랙 B (B5)    시스템 추출 + 인터페이스 분할. Lua 이전에 반드시 끝낸다.
Phase 4  Lua 트리거 (B4 흡수)
Phase 5  맵 에디터
Phase 6  Steam / 워크샵 / 출시 폴리시
```

Phase 1과 3이 리팩터링, 2·4·5·6이 기능 추가입니다.
**리팩터링 구간에는 새 기능을 넣지 않습니다** — 회귀가 생겼을 때 원인이 리팩터링인지 신기능인지
구분할 수 없게 되고, 그 순간 worldHash 회귀 검사가 무용지물이 됩니다.

---

### Phase 0. 기준선 + 안전망

코드 변경 없음(테스트 하네스 제외). **이 단계를 건너뛰면 이후 전부가 도박이 됩니다.**
리팩터링은 "동작을 바꾸지 않는 변경"이고, 그걸 증명하는 장치가 없으면 리팩터링이 아니라 재작성입니다.

```text
문서 (2026-09-21 완료):
- DEVELOPMENT_PLAN.md 1장·2.3절 갱신, 2.1/2.2를 이력으로 표기
- 이 문서와 MAP_FORMAT_SPEC.md를 docs/에 편입하고 README·ARCHITECTURE·SOURCE_STRUCTURE에서 링크

안전망 (남은 작업 — 리팩터링 착수 전 필수):
- 골든 해시 기록: portfolio 맵의 초기 / 30틱 / 90틱 worldHash를 저장소에 커밋
- rts_headless_smoke 확장:  --map <path> --ticks N --verify-hash <expected>
    · 같은 맵 + 같은 입력 2회 실행 -> 최종 해시 동일       (실행 간 재현성)
    · 임의 틱에서 Save -> Load -> 이후 N틱 해시 동일       (스냅샷 완전성)
    · 기록된 리플레이 재생 -> divergence 0건               (명령 스트림 재현성)
- 위 3종을 CTest 케이스로 등록. 한 명령으로 돌아가야 한다.

완료 기준:
- 리팩터링 커밋 하나를 만든 뒤 "동작이 같다"를 사람 눈이 아니라 명령 하나로 증명할 수 있다.
- 해시가 깨졌을 때 어느 틱에서 갈라졌는지 로그로 좁힐 수 있다.
```

**이 안전망은 나중에 그대로 워크샵 맵 검증 도구가 됩니다.** 맵 제작자가 자기 맵으로 같은 명령을 돌려
결정론 위반을 스스로 확인할 수 있게 되므로, 투자 대비 회수가 두 번 일어납니다.

---

### Phase 1. 리팩터링 트랙 A — 타입과 모델 (B1 · B6)

**이 프로젝트에서 가장 큰 단일 리팩터링입니다.** 그리고 미룰수록 비싸집니다.
enum 제거(B1)와 `Unit` 분해(B6)를 하나의 트랙으로 묶습니다 — 같은 코드를 두 번 고치지 않기 위해서입니다.

#### 1.1 죽은 코드 제거  *(위험도 0)*

1.2절의 목록을 삭제합니다. 빌드에 포함되지 않은 파일들이라 회귀가 없고,
이후 모든 논의에서 "ECS가 이미 있다"는 혼선이 사라집니다.

#### 1.2 특성화 조사  *(코드 변경 없음 · 설계 산출물)*

```text
- GameLogicManager.cpp / Unit.cpp / GameUIManager.cpp / SfmlHudOverlay.cpp에서
  UnitType:: · BuildingType:: · ResourceType:: 출현을 전수 조사한다.
- 각 출현을 "이 코드가 실제로 알고 싶었던 것"으로 번역해 역할(role) 목록을 만든다.
    unitType() == Worker   -> 채집 능력이 있는가
    type == TownHall       -> 자원 반납 지점인가 / 주요 건물인가
    type == Barracks       -> 이 팀의 병력 생산 건물인가 (AI 프로필이 지정)
- 산출물: 역할 목록 = (a) StaticData에 추가할 속성 목록
                     = (b) 추출할 컴포넌트 목록
  두 목록이 같은 것이 정상이다. 다르면 경계가 잘못 그어진 것이다.
```

**이 조사가 Phase 1의 설계 전부입니다.** 여기서 나온 목록이 틀리면 뒤의 모든 커밋이 틀립니다.
코드를 한 줄도 바꾸지 않으므로 시간을 충분히 씁니다.

#### 1.3 GameLogicManager 기계적 TU 분할  *(위험도 0 · 선택이지만 강력 추천)*

클래스 구조를 바꾸지 않고 **구현 파일만** 쪼갭니다.

```text
src/game/game/GameLogicManager.cpp (105 KB)
  -> GameLogicManager.cpp              생성자 / update / tick / 명령 라우팅
     GameLogicManager_Combat.cpp
     GameLogicManager_Economy.cpp
     GameLogicManager_Production.cpp
     GameLogicManager_Construction.cpp
     GameLogicManager_Orders.cpp
     GameLogicManager_Ai.cpp
     GameLogicManager_Replay.cpp
```

같은 클래스의 멤버 함수를 여러 번역 단위에 나눠 정의하는 것뿐이라 **동작이 바뀔 수 없습니다.**
얻는 것: 이후 모든 편집의 탐색 비용이 급감하고, 증분 빌드가 짧아지며,
Phase 3에서 진짜 시스템으로 승격할 때 **경계가 이미 그어져 있습니다.**

#### 1.4 능력 질의 치환  *(enum은 그대로 두고 분기의 근거만 데이터로)*

```cpp
// before
if (unit.unitType() == UnitType::Worker) { ... }
// after
if (unit.staticData().canGather) { ... }
```

타입 시스템은 아직 건드리지 않습니다. 역할 하나 = 커밋 하나로,
`canGather` -> `isDropOff` -> `producesUnits` -> … 순서로 끊어서 진행하고 커밋마다 해시를 검증합니다.
이 단계가 끝나면 게임 로직에서 enum 비교가 사라지고, enum은 "생성/조회 키"로만 남습니다.

#### 1.5 컴포넌트 추출  *(B6)*

```text
Unit  (셸: EntityId, team, position, hp, action, staticData 참조)
 +- MovementComponent   path, gridPath, moveTarget, finalTargetWorld, moveSpeed
 +- CombatComponent     attackPhase, timer, targetId, weapon/armor, splash, domain
 +- GatherComponent     WorkerGatherState 그대로            (optional)
 +- BuildComponent      buildTargetId, buildTimeSeconds     (optional)
 +- OrderComponent      orderQueue, patrol / attackMove 상태
 +- VisionComponent     sightRange
```

`std::optional<T>`로 보유하면 **컴포넌트의 유무 = 능력의 유무**가 되고,
1.4의 질의가 자연스럽게 `unit.gather().has_value()`로 수렴합니다.
`Unit::RuntimeState`가 이미 이 묶음의 직렬화 뷰이므로 save/load 코드는 오히려 단순해집니다.

추출 순서: `GatherComponent`(상태만 이동하고 연산은 불변 -> 해시 검증의 첫 시험대)
-> `CombatComponent` -> `MovementComponent` -> `OrderComponent`.

> **하지 말 것: 전면 ECS(SoA 컴포넌트 배열 + 쿼리).**
> 캐시 이득은 엔티티 수천~수만에서 의미가 있는데 현재 규모는 수백이고,
> 실제 병목이었던 A* 틱 스톨은 이미 해결되었습니다. 반면 비용은 worldHash·save/load·replay를
> 전부 다시 맞추는 것입니다. 필요해지면 컴포넌트 구조 위에서 나중에 얼마든지 갈 수 있습니다.

#### 1.6 TypeId 전환

```cpp
// core/type/TypeId.hpp
namespace rts::core {
    // 문자열 id를 인터닝한 핸들. 비교/해시는 O(1), 직렬화는 문자열.
    class TypeId {
    public:
        static TypeId intern(std::string_view id);
        static std::optional<TypeId> find(std::string_view id);
        std::string_view str() const noexcept;
        uint32_t index() const noexcept;      // 배열 인덱싱용 (런타임 전용)
        uint64_t stableHash() const noexcept; // FNV-1a(str) — WorldHash에는 이것만 사용
        bool operator==(const TypeId&) const = default;
    private:
        uint32_t m_index { 0 };
    };
}
```

**결정론 상 가장 중요한 한 줄:** `worldHash()`는 `index()`가 아니라 `stableHash()`를 씁니다.
인터닝 순서는 맵 로드 순서에 따라 달라지므로, `index()`를 해시에 넣으면 같은 상태가 다른 해시를 냅니다.

```text
1. TypeId 도입. enum은 남겨두고 양방향 매핑.
2. DataRegistry를 TypeId 키로 전환. enum 오버로드는 얇은 어댑터로 유지.
3. 모델 멤버를 TypeId로 교체. HUD 아이콘 / 사운드 / 애니메이션 매핑도 id 기반으로.
4. seedDefaults()의 하드코딩 스탯을 data/rulesets/core/*.json으로 이관 (JSON이 단일 진실원).
5. enum과 어댑터 제거.
```

#### 1.7 데이터가 능력을 결정

```jsonc
"worker": { "components": ["move", "gather", "build"], "moveSpeed": 90 }
"archer": { "components": ["move", "attack"], "range": 7, "projectile": "arrow" }
```

여기까지 오면 **맵의 룰셋 오버레이가 유닛을 정의**할 수 있습니다.
요구사항 1의 "Unit Setting"이 성립하는 지점입니다.

```text
Phase 1 완료 기준:
- 새 유닛을 units.json에 추가하는 것만으로 게임에 등장한다 (재컴파일 없음).
- grep으로 UnitType:: / BuildingType:: 가 0건.
- Warrior 인스턴스가 채집 상태를 들고 다니지 않는다.
- 전 구간에서 90틱 worldHash가 Phase 0 골든값과 동일하다.
```

**리스크:** 1.4~1.6은 `Unit.cpp`(45 KB)와 `GameLogicManager.cpp`(105 KB) 전반을 건드립니다.
반드시 역할/컴포넌트 **하나씩** 끊어서 커밋하고 커밋마다 해시를 돌립니다.
컴포넌트로 옮기면서 **필드 순서나 float 연산 순서가 바뀌면 해시가 달라집니다** —
해시가 깨지면 "리팩터링이 동작을 바꿨다"는 신호이므로, 넘어가지 말고 그 커밋에서 해결합니다.

---

### Phase 2. 맵 패키지와 지형 (B2, B3)

스펙은 [`MAP_FORMAT_SPEC.md`](MAP_FORMAT_SPEC.md)에 있습니다. 여기서는 순서만.

```text
작업:
1. external/에 miniz vendoring (ZIP 읽기/쓰기)
2. core/map/MapPackage — ZIP 열기, 매니페스트 파싱, 검증기, contentHash
3. MapData를 다중 슬롯으로 확장: players[] 벡터, 팀/동맹, 슬롯별 시작 자원
   → GameWorld::m_playerResources는 이미 map<int,...>이므로 여기는 수월함
   → GameLogicManager::m_lastResourceLog[3] 같은 고정 배열 제거
4. TileStaticData 재작성 + 타일셋 로더 + terrain.bin 디코더 → TileMapSoA 채우기
5. 렌더러: 고정 배경 대신 terrain 레이어를 타일셋으로 그리기 (청크 단위 VertexArray 캐시)
6. 길찾기/충돌이 blockedTiles 대신 TileMapSoA의 moveCost/flags를 읽도록 전환
7. 레거시 임포터: .json/.tmx → MapPackage 변환, portfolio/tiled_skirmish를 .rtsmap으로 재배포
8. ReplayLog/Save를 mapPath → {uuid, revision, contentHash}로 전환

완료 기준:
- 4인 맵이 로드되고 각 슬롯이 다른 시작 자원으로 시작한다.
- 물/절벽/숲이 시각적으로 구분되고 길찾기·시야가 지형을 따른다.
- 변환된 portfolio.rtsmap의 초기 worldHash가 portfolio.tmx와 동일하다.
```

---

### Phase 3. 리팩터링 트랙 B — 규칙 계층 분해 (B5)

**Lua를 얹기 전에 반드시 해야 합니다.** 105 KB짜리 `GameLogicManager`에 트리거 훅을 박으면
그 파일이 150 KB가 되고 결정론 감사가 불가능해집니다.

Phase 1.3에서 구현 파일을 기계적으로 쪼개 두었고 1.5에서 컴포넌트가 나왔으므로,
여기서는 **그 경계를 진짜 클래스로 승격**하는 작업이 됩니다.
각 시스템이 소유할 데이터는 이미 컴포넌트가 정의하고 있습니다.
`IGameElement`의 인터페이스 분할(IDamageable / IMovable / IAttacker / IGatherable / IProducer)도
이 단계에서 함께 처리합니다 — 컴포넌트가 없으면 어떤 인터페이스를 떼어낼지 알 수 없기 때문입니다.

```text
현재:  GameLogicManager  =  명령 처리 + 경제 + 전투 + 생산 + 건설 + AI + 승패 + 리플레이 게이트

목표:
  core/rules/
    EconomySystem      자원 획득/소비/인구
    CombatSystem       타겟팅/사거리/투사체/스플래시
    ProductionSystem   생산 큐/스폰/rally
    ConstructionSystem 배치 검증/건설 진행
    OrderSystem        명령 큐/재타겟/자동획득
  game/scenario/
    ScenarioController 승패 프리셋 + 트리거 실행 + 목표 상태
  game/ai/
    AiController       AI 프로필(데이터) 기반. 특정 건물 id를 코드가 알지 않음.
  game/game/
    GameLogicManager   위 시스템들의 조립 + 명령 라우팅만 (목표: 15 KB 이하)
```

핵심 규칙 하나: **시스템은 서로를 직접 호출하지 않고 틱 내 고정 순서로 실행**됩니다.
현재 `tick()`의 실행 순서가 곧 결정론의 일부이므로, 분해하면서 순서를 바꾸면 해시가 바뀝니다.
분해 전후 해시 동일성을 각 커밋의 합격 기준으로 둡니다.

```text
완료 기준:
- GameLogicManager.cpp < 20 KB
- 각 시스템이 독립적으로 단위 테스트 가능 (GameWorld + 시스템 하나만으로)
- 분해 전후 90틱 worldHash 동일
```

---

### Phase 4. Lua 트리거 — 결정론 계약

상세 규칙은 4장. 여기서는 작업 항목만.

```text
작업:
1. external/에 Lua 5.4 vendoring. 커스텀 allocator(메모리 캡) + 인스트럭션 훅.
2. core/script/ScriptVm — 샌드박스 환경 구성, 표준 라이브러리 화이트리스트
3. core/script/ScriptApi — rts.* 바인딩. 모든 인자/반환은 정수 또는 문자열.
4. core/script/ScriptState — 엔진 소유 지속 상태 저장소. Save/Load/WorldHash에 포함.
5. ScenarioController가 틱 고정 시점에 트리거 평가 → LogicCommand 발행
6. 내장 승패 프리셋을 엔진 내장 Lua로 구현 (코드 경로 단일화)
7. 결정론 회귀 테스트: 같은 맵+같은 입력 2회 실행 해시 비교, Save→Load 해시 비교

완료 기준:
- 맵의 scripts/main.lua가 유닛 생성/승패/메시지를 제어한다.
- 트리거가 개입한 매치의 리플레이가 hash divergence 없이 재생된다.
- Save/Load 후 트리거 상태(웨이브 카운터 등)가 이어진다.
```

---

### Phase 5. 내장 맵 에디터

```text
형태: RTS.exe 메인 메뉴 → "맵 에디터" (별도 실행 파일 아님)
      같은 렌더러·같은 MapPackage API를 쓰므로 에디터가 곧 포맷의 참조 구현이 된다.

기능 (1차):
- 지형 브러시: 타일셋 팔레트, 사각/원 브러시, 이동비용·플래그 수동 오버라이드
- 엔티티 배치: 타입 목록(룰셋에서 자동 생성), 소유주/HP%/자원량/tag 인스펙터
- 플레이어 슬롯 패널: 컨트롤러/팀/색/시작자원/시작카메라
- 영역(region) 그리기 + 이름 지정
- 룰셋 오버레이 편집기: 기본값 대비 변경분만 표시하고 저장
- 스크립트 편집기: 텍스트 + 문법 오류 표시 + 트리거 템플릿 스니펫
- 테스트 플레이: 저장 없이 현재 편집본을 즉시 실행, ESC로 에디터 복귀
- 검증 패널: MAP_FORMAT_SPEC 6장의 검사를 실시간 표시

완료 기준:
- 에디터만으로 새 맵을 만들어 저장 → 게임에서 로드 → 완주할 수 있다.
- 저장→로드→저장 라운드트립에서 contentHash가 보존된다.
```

스크립트 편집기는 "Lua를 처음 보는 사람"이 막히는 지점입니다.
드롭다운으로 조건/액션을 고르면 Lua 코드를 생성해 주는 **트리거 마법사**를 같이 두는 것을 권합니다 —
선언형 UI의 편의와 스크립트의 표현력을 둘 다 가져갑니다.

---

### Phase 6. Steam / 워크샵 / 출시

```text
- Steamworks SDK 연동: 초기화, 업적(선택), 클라우드 세이브
- UGC: 맵 업로드(preview.png + 태그 + 설명), 구독 맵 자동 로드, 업데이트 시 revision 증가
- 구독 맵 경로를 맵 목록에 병합, contentHash로 중복 제거
- 크래시 리포팅, 로그 수집, 설정 화면(해상도/볼륨/키 바인딩)
- 스토어 자산: 트레일러, 스크린샷, 설명. README의 게임플레이 GIF도 여기서 해결
- 남아 있던 UX 항목 흡수: RallyPoint 월드 마커, InvalidCommand 피드백, 우클릭 resolver 정리
```

---

## 3. 진행 중 지켜야 할 불변식

모든 Phase에서 매 커밋마다 성립해야 합니다.

```text
1. rts_headless_smoke 통과
2. 같은 맵 + 같은 입력 → 같은 최종 worldHash (2회 실행 비교)
3. Save → Load → 같은 틱 worldHash 동일
4. 리플레이 재생 중 hash divergence 0건
5. 시뮬레이션 경로에 새 부동소수 도입 금지 (신규 코드는 Fixed 또는 정수)
```

2~4번을 CI로 돌리기 위해 `rts_headless_smoke`를 확장합니다:
`--map <path> --ticks N --verify-hash` 형태로 임의 맵을 검증할 수 있게 하면
워크샵 맵 제작자도 같은 도구로 자기 맵을 검사할 수 있습니다.

---

## 4. Lua 결정론 계약

**이 장은 규범(normative)입니다.** 여기서 벗어나는 스크립트는 로더가 거부하거나 런타임이 중단시킵니다.

### 4.1 샌드박스

```text
허용:  assert, error, ipairs, pcall, xpcall, select, tonumber, tostring, type, unpack
       string.* (전체), table.insert/remove/concat/sort, math.* (random/randomseed 제외)
       coroutine.* (rts.wait 구현용)

금지:  io, os, package, require, dofile, loadfile, load, loadstring, debug,
       collectgarbage, rawset/rawget/rawequal, setmetatable/getmetatable,
       pairs, next        ← 순회 순서가 비결정적이므로 제거
       math.random, math.randomseed  ← rts.random으로 대체

전역:  _G는 읽기 전용 프록시. 스크립트가 만드는 전역 변수는 맵별 샌드박스 테이블에 격리.
```

`pairs`/`next` 제거가 가장 낯선 부분입니다. 대신 엔진이 **정렬이 보장된 배열**만 돌려주고,
스크립트는 `ipairs`로만 순회합니다. 연관 배열이 필요하면 `rts.state`의 타입 저장소를 씁니다.

### 4.2 수치

```text
- Lua 5.4의 정수 서브타입만 사용. API 인자에 float이 오면 error.
- 거리/속도 등 소수가 필요한 값은 "밀리 단위 정수"로 표현 (1.5 타일 → 1500).
- 나눗셈은 // (정수 나눗셈)만. / 는 린터가 경고.
- 좌표는 전부 타일 단위 정수. 월드 좌표가 필요하면 rts.toWorld(tile) 사용.
```

### 4.3 실행 모델

```text
- 스크립트는 로직 스레드에서만, 틱 경계에서만 실행된다. 렌더/오디오 스레드에서 접근 금지.
- 틱 내 실행 순서: (priority ASC, scriptFile ASC, registrationIndex ASC) 고정 정렬.
- 실행 시점은 틱 내 한 곳: 명령 dispatch 이후, 시스템 tick 이전.
- 스크립트가 월드를 직접 변경하지 않는다. rts.* 액션은 LogicCommand를 큐에 넣고,
  다음 틱의 dispatch에서 적용된다. → 리플레이·해시·네트워크와 같은 경로를 탄다.
- rts.units.query()는 항상 EntityId 오름차순 배열을 반환한다.
- rts.random(n)은 (mapContentHash, matchSeed, tick, callIndex)로 결정되는 counter-based PRNG.
  전역 상태가 없으므로 Save/Load와 리플레이에서 자동으로 재현된다.
```

### 4.4 상태 저장

```text
- 틱을 넘어 유지되어야 하는 값은 반드시 rts.state에 넣는다.
    rts.state.set("wave", 3)          -- int | bool | string | EntityId 배열만
    rts.state.get("wave", 0)
- rts.state는 엔진이 소유한다. Save/Load에 포함되고, WorldHash에도 포함된다.
- 클로저/업밸류/모듈 지역변수에 담긴 상태는 저장되지 않는다.
  Load 시 VM을 새로 만들고 main.lua를 처음부터 재실행한 뒤 rts.state만 복원한다.
- 에디터 테스트 플레이는 "임의 시점 Save → Load → 해시 비교"를 자동 수행해
  스크립트가 이 계약을 어겼는지 제작자에게 알려준다.   ★ 이게 없으면 제작자는 계약 위반을 모른다
```

### 4.5 예산과 안전

```text
- lua_sethook(LUA_MASKCOUNT)으로 틱당 인스트럭션 상한 (기본 200k, 매니페스트로 조정 가능).
  ★ 시간이 아니라 명령 수 기준이므로 기기 성능과 무관하게 결정적이다.
- 커스텀 allocator로 메모리 상한 (기본 8 MB).
- 상한 초과 시: 해당 트리거 비활성화 + 로그 + HUD 경고. 게임은 계속된다(크래시 금지).
- 스크립트 error는 매치를 죽이지 않는다. 해당 트리거만 꺼지고 사유가 기록된다.
- 컴파일된 바이트코드 로드 금지 (소스만 허용).
```

### 4.6 API 스케치

```lua
-- scripts/main.lua

local wave = rts.state.get("wave", 0)

-- 30초(900틱)마다 웨이브
rts.every(900, function()
    local n = rts.state.get("wave", 0) + 1
    rts.state.set("wave", n)

    local spawn = rts.region("enemy_spawn")
    for i = 1, n * 2 do
        rts.units.create("warrior", 1, spawn.x1 + (i % 4), spawn.y1)
    end
    rts.ui.message(0, "@msg.wave_incoming", { n })
end)

-- 플레이어 본진이 파괴되면 패배
rts.on("unit_destroyed", function(e)
    if e.tag == "player_main_base" then
        rts.game.lose(0)
    end
end)

-- 특정 영역 점령 시 승리
rts.every(30, function()
    local held = rts.units.query{ owner = 0, region = "victory_point" }
    if #held >= 3 then
        rts.game.win(0)
    end
end)
```

| 그룹 | 함수 |
|---|---|
| 스케줄 | `rts.every(ticks, fn)`, `rts.after(ticks, fn)`, `rts.on(event, fn)`, `rts.wait(ticks)` |
| 조회 | `rts.units.query{owner,type,region,tag,alive}`, `rts.units.byTag(tag)`, `rts.units.count{...}` |
| 조작 | `rts.units.create/kill/damage/move/order/setOwner/setTag` |
| 플레이어 | `rts.player.resources.add/set/get`, `rts.player.setAlliance`, `rts.player.supply` |
| 월드 | `rts.region(name)`, `rts.terrain.get(x,y)`, `rts.terrain.setFlags(x,y,mask)` |
| UI | `rts.ui.message`, `rts.ui.objective`, `rts.ui.ping`, `rts.ui.centerCamera` |
| 게임 | `rts.game.win/lose/draw`, `rts.game.tick()`, `rts.random(n)` |
| 상태 | `rts.state.get/set/has/clear` |

---

## 5. 리스크

| 리스크 | 영향 | 완화 |
|---|---|---|
| **Phase 1이 길어진다** | enum 치환이 105 KB 파일 전반에 걸쳐 있어 몇 주 단위 작업. 중간에 지치면 반쯤 전환된 상태로 굳는다. | 역할(role) 단위로 쪼개 커밋. 각 커밋마다 smoke + 해시 검증. "절반만 전환된 상태도 출하 가능"하게 어댑터 유지. |
| **Lua 결정론 위반을 늦게 발견** | 워크샵 맵의 리플레이가 깨진 뒤에야 알게 됨 | 에디터 테스트 플레이가 Save/Load 해시 검증을 자동 수행. CI가 2회 실행 해시 비교. |
| **float 잔재** | 충돌·사거리·투사체가 아직 float. 기기 간 재현성 없음. | 1차 출시(싱글)에서는 허용. 단 **신규 코드는 금지**. 멀티플레이어를 열려면 Phase 7로 별도 마이그레이션. |
| **워크샵 맵의 악의적 입력** | 크래시, 무한 루프, 파일 접근 | MAP_FORMAT_SPEC 6장 검증 + 4.5 예산 + 샌드박스. 로더 실패는 항상 "거부"이지 "조용한 폴백"이 아니다. |
| **에디터 UX가 ImGui 한계에 부딪힘** | 타일 브러시·인스펙터는 되지만 노드 그래프류는 힘듦 | 1차는 텍스트 스크립트 + 템플릿 스니펫으로 범위 고정. 비주얼 트리거 편집기는 출시 후. |
| **범위 확장** | 캠페인·멀티플레이어가 끼어들면 출시가 무한히 밀림 | 1차 범위는 스커미시+에디터+워크샵으로 고정. 다만 Lua 계약과 TypeId는 둘 다를 열어두는 설계. |

---

## 6. 지금 착수할 티켓

```text
1. [Phase 0] 문서 동기화                                              -> 2026-09-21 완료
2. [Phase 0] portfolio 맵의 초기/30틱/90틱 worldHash를 골든값으로 커밋
3. [Phase 0] rts_headless_smoke에 --map / --ticks / --verify-hash 추가,
             2회 실행 비교 · Save/Load 해시 · 리플레이 divergence를 CTest 케이스로 등록
4. [Phase 1.1] 죽은 ECS 스텁 제거 (core/entity/*, ecs/Registry.hpp, ecs/Entity.hpp)
5. [Phase 1.2] UnitType:: · BuildingType:: 출현 전수 조사 -> 역할/컴포넌트 목록 도출
6. [Phase 1.3] GameLogicManager.cpp를 기능별 번역 단위로 기계 분할
7. [Phase 1.4] 첫 역할 치환: UnitType::Worker -> staticData().canGather
8. [Phase 1.5] 첫 컴포넌트 추출: GatherComponent
```

**3번까지가 안전망입니다. 4번 이후는 3번이 끝나기 전에 시작하지 않습니다.**

5번(특성화 조사)이 이 트랙 전체의 설계입니다. 거기서 나온 역할 목록이 곧
`UnitStaticData`/`BuildingStaticData`에 추가할 속성 목록이자 추출할 컴포넌트 목록이며,
두 목록이 일치하지 않으면 경계가 잘못 그어진 것입니다.

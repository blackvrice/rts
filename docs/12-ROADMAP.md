# 12. 로드맵

> **계획 문서.** "다음에 뭘 할지"를 정할 때 봅니다.
> 현재 상태는 [00. 개요](00-OVERVIEW.md) 4장, 구조적 문제는 [02. 아키텍처](02-ARCHITECTURE.md) 9장.

기준: 2026-09-21

---

## 1. 전체 순서

```text
Phase 0  기준선 + 안전망        코드 변경 없음(하네스 제외). 이후 전부의 전제.
Phase 1  리팩터링 트랙 A        타입과 모델 (A1 · A6)
Phase 2  맵 패키지 + 지형       (A2 · A3)
Phase 3  리팩터링 트랙 B        규칙 계층 분해 + 인터페이스 분할 (A5)
Phase 4  Lua 트리거             (A4 흡수)
Phase 5  내장 맵 에디터
Phase 6  Steam / 워크샵 / 출시
```

`A1`~`A7`은 [02. 아키텍처](02-ARCHITECTURE.md) 9장의 구조적 문제 번호입니다.

**게임 내용의 순서는 따로 있습니다.** 여섯 진영(자원, 진영, 기술, 연구)은 [20장](20-SIX-FACTIONS-PLAN.md) 6장의 0~10단계로 넣습니다([ADR-0022](adr/0022-six-factions.md)).
데이터 팩과 시나리오 트리거의 자리는 그 1단계에서 Phase 2의 맵 형식과 함께 둡니다.

### 두 가지 규칙

```text
1. 각 Phase는 끝나면 게임이 여전히 돌아가야 한다. 빅뱅 리팩터링은 하지 않는다.
2. 리팩터링 구간(Phase 1·3)에 새 기능을 넣지 않는다.
   회귀가 생겼을 때 원인이 리팩터링인지 신기능인지 구분할 수 없게 되고,
   그 순간 해시 회귀 검사가 무용지물이 된다.
```

---

## Phase 0. 기준선 + 안전망

**이 단계를 건너뛰면 이후 전부가 도박이 됩니다.**
리팩터링은 "동작을 바꾸지 않는 변경"이고, 그걸 증명하는 장치가 없으면 재작성입니다.

```text
문서 (2026-09-21 완료):
- docs/ 문서 세트 전면 재작성
- 폐기: DEVELOPMENT_PLAN.md · RTS_GAME_BLUEPRINT.md · SOURCE_STRUCTURE.md
        docs/ARCHITECTURE.md · QA_CHECKLIST.md · ENGINE_ROADMAP.md · MAP_FORMAT_SPEC.md

안전망 (2026-09-21 구현 — 빌드/실행 검증 대기):
- tests/rts_sim_check.cpp   별도 타깃. rts_headless_smoke(계약, L2)와 역할을 나눈다.
    --map / --ticks / --hash-at / --print-hash / --golden
    --repeat (D1) / --save-at (D2) / --replay-roundtrip (D3) / --verbose
    실패 시 틱 -> 엔티티 -> 필드까지 좁혀 출력하고 의심 범주를 제시한다
- GameLogicManager 에 public 도구 진입점 추가 (기존 private API로 넘기는 얇은 전달자)
    loadMatch / saveMatch / loadMatchFrom / playReplay / startRecording / saveReplayTo
- CMake: RTS_SIM_SOURCES 로 두 테스트 타깃이 소스 목록을 공유
- CTest 4종: det_golden_portfolio / det_repeat_run / det_save_load / det_replay_divergence
- tests/golden/portfolio.json (값은 비어 있음) + tests/golden/README.md
- .gitignore

검증 완료 (2026-09-21):
- rts_sim_check 빌드 성공 (-j 1. 병렬 빌드 이슈는 11-BUILD 9장 참조)
- --repeat 통과 -> 이 코드는 실행 간 재현성이 있다
- 골든 해시 기록 완료 (HEAD 8959555, simVersion 1):
    tick  0  0x5b98b1f4e4193d5e
    tick 30  0xb58092c78dfe22be
    tick 90  0xdd05c543ffdd704a
- 실측 성능: max 0.85 ms/tick, 90틱 66.8 ms
- 빌드 부산물 git rm --cached 완료

완료 기준 — 달성:
- 리팩터링 커밋 하나를 만든 뒤 "동작이 같다"를 명령 하나로 증명할 수 있다.
    ctest --test-dir cmake-build-debug --output-on-failure
```

**Phase 0 완료. Phase 1 착수 조건이 성립했습니다.**

상세: [10. 테스트 전략](10-TESTING.md) 4장.

---

## Phase 1. 리팩터링 트랙 A — 타입과 모델

**가장 큰 단일 리팩터링이고, 미룰수록 비싸집니다.**
enum 제거(A1)와 `Unit` 분해(A6)를 한 트랙으로 묶습니다 — 같은 코드를 두 번 고치지 않기 위해서입니다.

### 1.0 명령 실행 틱 도입 *(작고 독립적 · 먼저 해도 됨)*

`LogicCommand`에 `executeAtTick`을 두고, `LogicThread`가 즉시 dispatch하는 대신
스케줄 큐에 넣어 해당 틱에 적용합니다. 싱글플레이는 `commandDelayTicks = 0`이라
체감 지연이 없습니다. ([ADR-0009](adr/0009-command-execution-tick.md))

```text
왜 지금: ReplayLog가 이미 명령에 틱을 스탬프하고 있어 구조가 절반 갖춰져 있다.
         나중에 하면 UI·AI·스크립트의 모든 명령 발행 지점을 다시 손봐야 한다.
효과:    적용 시점이 스레드 경주가 아니라 명령의 필드로 결정된다.
         "라이브 플레이 = 그 리플레이"가 구조적으로 보장된다.
         lockstep이 값 하나 변경으로 가능해진다.
주의:    골든 해시가 바뀔 수 있다(적용 틱이 달라질 수 있으므로). 갱신하고 기록한다.
```

### 1.1 죽은 코드 제거 *(위험도 0)* — 2026-09-21 CMake 정리 완료

전수 조사 결과 이 헤더들은 **`CMakeLists.txt`의 헤더 나열에만** 등장하고
`#include` 하는 코드가 한 곳도 없었습니다. `add_executable`의 헤더 항목은 IDE 표시용이라
제거해도 빌드가 바뀌지 않습니다.

```text
제거 완료 (CMakeLists.txt 헤더 나열에서):
  core/ecs/Entity.hpp · Registry.hpp
  core/entity/UnitEntity.hpp · BuildingEntity.hpp · TileInstance.hpp
  core/prototype/UnitPrototypeLoader.hpp

남은 작업 (파일 삭제 — git rm):
  include/core/ecs/Entity.hpp
  include/core/ecs/Registry.hpp
  include/core/entity/UnitEntity.hpp
  include/core/entity/BuildingEntity.hpp
  include/core/entity/TileInstance.hpp
  include/core/prototype/UnitPrototypeLoader.hpp

유지: core/ecs/EntityId.hpp · EntityManager.hpp   (실제로 쓰인다)
유지: core/data/TileStaticData.hpp                (죽은 코드가 아니라 Phase 2 재작성 대상)
```

### 1.2 특성화 조사 *(코드 변경 없음 · 설계 산출물)*

```text
- GameLogicManager.cpp / Unit.cpp / GameUIManager.cpp에서
  UnitType:: · BuildingType:: · ResourceType:: 출현을 전수 조사한다.
- 각 출현을 "이 코드가 실제로 알고 싶었던 것"으로 번역해 역할 목록을 만든다.
    unitType() == Worker  ->  채집 능력이 있는가
    type == TownHall      ->  자원 반납 지점인가 / 주요 건물인가
    type == Barracks      ->  이 팀의 병력 생산 건물인가 (AI 프로필이 지정)
- 산출물: 역할 목록 = StaticData에 추가할 속성 목록 = 추출할 컴포넌트 목록
  세 목록이 일치하지 않으면 경계가 잘못 그어진 것이다.
```

**이 조사가 Phase 1의 설계 전부입니다.** 여기서 나온 목록이 틀리면 뒤의 모든 커밋이 틀립니다.
코드를 한 줄도 바꾸지 않으므로 시간을 충분히 씁니다.

> **2026-09-21 완료 → [13. 역할 조사](13-ROLE-SURVEY.md)**
>
> 주요 결과:
> - 총 132곳 (리터럴 75 + 접근자 57). 두 매니저에 61곳(46%)이 몰려 있다.
>   "150 KB 전반에 흩어져 있다"던 기존 서술은 과장이었다.
> - `isWorker()` 25곳이 **넷으로 갈린다**: `canGather` / `canBuild` /
>   `autoAcquiresTargets` / `countsAsArmy`. 일꾼도 공격은 할 수 있으므로
>   "전투 가능"과 "스스로 교전"과 "병력 집계"는 서로 다른 질문이다.
> - 세이브 파일에 **enum 인덱스가 직렬화**되어 있다. enum 순서를 바꾸면 기존 세이브가
>   조용히 깨진다. 지금도 잠재 버그이므로 Phase 1 전에도 순서를 건드리지 않는다.
> - `PlayerResourceState`가 `gold`/`wood`를 필드로 갖고 있어 새 자원을 데이터로 추가할 수
>   없다. worldHash와 세이브 포맷을 함께 건드리므로 **Phase 2로 이관 권장**.
> - `GameUIManager`의 enum→문자열 switch 12줄은 TypeId가 들어오면 통째로 사라진다
>   (`DataRegistry::unitSpriteSet`과 이미 중복).

참고: `BuildingStaticData::isDropOff`와 `produces`가 이미 좋은 선례입니다 —
"타운홀인가"가 아니라 "반납 지점인가", "무엇을 생산하는가"를 묻습니다.

> **1.5d 를 뒤로 미뤘습니다** (2026-09-21). `Combat`/`Movement`/`Order` 묶기는
> Phase 1 의 완료 기준 어느 것도 진전시키지 않습니다 — 그 이득은 Phase 3 에서
> 시스템으로 승격할 때 나옵니다. 반면 `TypeId`(1.6)는 "새 유닛을 units.json 에
> 추가하는 것만으로 등장한다"와 "enum 비교 0건"을 직접 막고 있는 것이고,
> 요구사항 1 의 마지막 관문입니다. 값이 큰 쪽을 먼저 합니다.

### 1.3 GameLogicManager 기계적 TU 분할 *(위험도 0)*

클래스 구조를 바꾸지 않고 구현 파일만 쪼갭니다.

```text
GameLogicManager.cpp (105 KB)
  -> GameLogicManager.cpp          생성자 / update / tick / 명령 라우팅
     _Combat.cpp  _Economy.cpp  _Production.cpp  _Construction.cpp
     _Orders.cpp  _Ai.cpp  _Replay.cpp
```

같은 클래스의 멤버 함수를 여러 번역 단위에 나눠 정의하는 것뿐이라 **동작이 바뀔 수 없습니다.**
탐색 비용이 급감하고, Phase 3에서 시스템으로 승격할 경계가 미리 그어집니다.

### 1.4 능력 질의 치환

```cpp
// before
if (unit.unitType() == UnitType::Worker) { ... }
// after
if (unit.staticData().canGather) { ... }
```

타입 시스템은 아직 건드리지 않습니다. **역할 하나 = 커밋 하나**로 끊고 커밋마다 해시를 검증합니다.
`canGather` → `isDropOff` → `producesUnits` → … 순서.

> 2026-09-21: 유닛 쪽 4종(`canGather` `canBuild` `autoAcquiresTargets` `countsAsArmy`)을
> `UnitStaticData` + `data/units.json`에 넣고 호출처 13곳을 모두 옮겼습니다.
> 표시용 3곳은 능력으로 유도했습니다 — 스프라이트 키는 `canGather`, HUD 종류는
> `canBuild || canGather`(= Build/Gather 버튼을 주는 대상). `Unit::isWorker()`는
> `[[deprecated]]`로 남겨 두었고, 빌드 경고가 0인 것을 확인한 뒤 삭제합니다.
> 건물 쪽(`isDropOff`, `produces`)은 이미 데이터이므로 남은 호출부 정리만 남았습니다.

끝나면 게임 로직에서 enum 비교가 사라지고, enum은 "생성/조회 키"로만 남습니다.

### 1.5 컴포넌트 추출

```text
Unit (셸: EntityId, team, position, hp, action, staticData 참조)
 ├─ MovementComponent · CombatComponent · OrderComponent · VisionComponent
 └─ GatherComponent · BuildComponent   (optional)
```

`std::optional<T>` 보유 → **컴포넌트의 유무 = 능력의 유무**.
`Unit::RuntimeState`가 이미 이 묶음의 직렬화 뷰이므로 save/load는 오히려 단순해집니다.

추출 순서: `Gather` → `Build` → `Combat` → `Movement` → `Order`.

**컴포넌트는 두 종류입니다. 섞지 마십시오.**

```text
능력형  Gather · Build
        일부 유닛만 가진다. std::optional 로 들고, 유무가 곧 능력이다.
        units.json 의 canGather / canBuild 가 수명을 정한다.

그룹형  Combat · Movement · Order
        모든 유닛이 가진다. optional 로 만들 이유가 없고, 만들면 worldHash 가
        "없는 컴포넌트의 필드"를 먹는 문제만 커진다.
        값 멤버로 두고, 목적은 Unit 셸을 줄이고 Phase 3 의 시스템 경계를 긋는 것이다.
```

능력형은 a(타입 분리) + b(optional 화) 두 단계, 그룹형은 a 단계만 밟습니다.

각 컴포넌트는 다시 둘로 끊습니다.

```text
a. 타입 분리      struct 를 자기 헤더로 옮기고, 접근을 접근자로 모은다.
                  멤버는 아직 값이다. 연산이 한 줄도 바뀌지 않으므로 해시가 같아야 한다.
b. optional 화    멤버를 std::optional 로 바꾸고, 수명을 applyStaticData 가 쥔다.
                  능력 질의는 플래그가 아니라 컴포넌트의 존재 여부가 된다.
```

> **b 단계의 함정 둘** (Gather 에서 실제로 밟았습니다)
>
> 1. **읽기/쓰기 접근자를 같은 이름으로 오버로드하지 마십시오.** 비-const 함수
>    안의 *읽기*까지 비-const 판을 타서, 읽었다는 이유만으로 컴포넌트가 생깁니다.
>    그러면 "유무 = 능력"이 조용히 깨집니다. `clearGatherState()` 는 전사의
>    이동/공격 전환에서도 불리므로 전사가 채집 컴포넌트를 갖게 됩니다.
>    읽기는 `gatherState() const` 하나만, 쓰기는 `mutableGather()` 로 이름을 나눕니다.
> 2. **const 접근자의 "빈 기본값"을 0 으로 채우지 마십시오.** 아래 함정 참조.

이렇게 끊는 이유는 **위험을 한 곳에 모으기 위해서**입니다. 호출처를 대량으로
고치는 작업(a)과 의미를 바꾸는 작업(b)을 한 커밋에 넣으면, 해시가 깨졌을 때
수십 곳 중 어디가 원인인지 알 수 없습니다. a 가 통과하면 b 의 diff 는 두 줄입니다.

> **함정 하나** — `GameWorld::worldHash()` 는 채집 능력이 **없는** 유닛에 대해서도
> `carryingType` `carryingAmount` `maxCarryAmount` `gatherProgressSeconds`
> `gatherPhase` `deliveryReady` `targetResourceId` `targetDropOffId` 를 먹입니다.
> 전사의 `maxCarryAmount` 도 지금 10 입니다. 따라서 b 단계에서 컴포넌트가 없는
> 유닛의 `runtimeState()` 가 0 을 보고하면 **아무도 채집하지 않은 상태에서 해시가
> 바뀝니다.** const 접근자는 반드시 `GatherComponent{}` 의 기본값을 돌려줘야 합니다.

### 1.6 TypeId 전환

```cpp
// core/type/TypeId.hpp
class TypeId {
public:
    static TypeId intern(std::string_view id);
    static std::optional<TypeId> find(std::string_view id);
    std::string_view str() const noexcept;
    uint32_t index() const noexcept;      // 런타임 배열 인덱싱 전용
    uint64_t stableHash() const noexcept; // FNV-1a(str) — worldHash에는 이것만
    bool operator==(const TypeId&) const = default;
};
```

**결정론상 가장 중요한 한 줄:** `worldHash()`는 `index()`가 아니라 `stableHash()`를 씁니다.
인터닝 순서는 맵 로드 순서에 따라 달라지므로 `index()`를 해시에 넣으면 같은 상태가 다른 해시를 냅니다
([03](03-DETERMINISM.md) H2).

```text
a. TypeId 도입. enum 은 그대로 둔다. 아무도 아직 쓰지 않으므로 동작이 바뀔 수 없다.
      -> 2026-09-21 완료. core/type/TypeId.{hpp,cpp}
b. DataRegistry 에서 TypeId 로 정적 데이터를 찾을 수 있게 한다. enum <-> TypeId 다리를 놓고,
   모든 *StaticData 가 자기 TypeId 를 들게 한다. **저장 키는 아직 enum 이다.**
      -> 2026-09-21 완료
c. 모델 멤버를 TypeId 로 교체하면서 **저장 키도 함께 뒤집는다.** HUD 아이콘 /
   사운드 / 애니메이션 매핑도 id 기반으로.
   ★ 세이브·리플레이의 raw enum index 를 문자열 id 로 바꾼다 (포맷 v3, simVersion 증가).
   ★ 세이브·리플레이의 raw enum index 를 문자열 id 로 바꾼다 (포맷 v3, simVersion 증가).
d. seedDefaults() 의 하드코딩 스탯을 data/rulesets/core/*.json 으로 이관. enum 과 어댑터 제거.
```

**b 에서 저장 키를 뒤집지 않은 이유:** 모델이 아직 enum 을 들고 있으므로, 저장 키만
TypeId 로 바꿔 봐야 모든 조회가 "enum -> TypeId -> 데이터" 로 한 번 더 도는 것뿐이고
얻는 것이 없습니다. 같은 파일을 두 번 고치게 되므로 c 에서 모델 교체와 함께 뒤집습니다.

a 를 따로 끊은 이유: 새 타입을 추가하는 것만으로는 **아무 동작도 바뀌지 않습니다.**
그 상태에서 해시가 그대로임을 확인해 두면, b~d 에서 해시가 깨졌을 때 TypeId 자체의
구현이 아니라 전환 과정을 의심할 수 있습니다.

`stableHash()` 값은 **얼려 두었습니다.** `rts_headless_smoke` 가
`stableHash("worker") == 0xa51a677d5b590177` 같은 단언을 들고 있습니다.
이 함수를 고치면 커밋된 골든 해시가 전부 무효가 되고 옛 리플레이·세이브가
divergence 를 냅니다 — 구현을 건드리면 그 단언이 먼저 깨집니다.

### 1.7 데이터가 능력을 결정

```jsonc
"worker": { "components": ["move", "gather", "build"], "moveSpeed": 90 }
"archer": { "components": ["move", "attack"], "attack": { "range": 7 } }
```

여기서 요구사항 1의 "Unit Setting"이 성립합니다. 스키마는 [06](06-DATA-SCHEMA.md) 3.3.

### 완료 기준

```text
[x] 새 유닛을 units.json에 추가하는 것만으로 게임에 등장한다 (재컴파일 없음)   -> 2026-12-26. 건물도 같다
[ ] grep으로 UnitType:: / BuildingType:: 가 0건
[ ] Warrior 인스턴스가 채집 상태를 들고 다니지 않는다
[ ] 전 구간에서 90틱 worldHash가 골든값과 동일하다
```

### 리스크

1.4~1.6은 `Unit.cpp`(45 KB)와 `GameLogicManager.cpp`(105 KB) 전반을 건드립니다.
반드시 역할/컴포넌트 **하나씩** 끊어 커밋하고 커밋마다 해시를 돌립니다.
컴포넌트로 옮기면서 **필드 순서나 float 연산 순서가 바뀌면 해시가 달라집니다** —
해시가 깨지면 "리팩터링이 동작을 바꿨다"는 신호이므로 그 커밋에서 해결합니다.

---

## Phase 2. 맵 패키지 + 지형

스펙: [04. 맵 포맷](04-MAP-FORMAT.md)

```text
1. external/에 miniz vendoring (ZIP 읽기/쓰기)
2. core/map/MapPackage — ZIP 열기, 매니페스트 파싱, 검증기, contentHash
3. MapData를 다중 슬롯으로 확장: players[] 벡터, 팀/동맹, 슬롯별 시작 자원
     GameWorld::m_playerResources는 이미 map<int,...>이므로 수월함
     GameLogicManager::m_lastResourceLog[3] 같은 고정 배열 제거
4. TileStaticData 재작성 + 타일셋 로더 + terrain.bin 디코더 -> TileMapSoA 채우기
5. 렌더러: 고정 배경 대신 terrain 레이어를 타일셋으로 그리기 (청크 VertexArray 캐시)
6. 길찾기/충돌이 blockedTiles 대신 TileMapSoA의 moveCost/flags를 읽도록 전환
7. 레거시 임포터: .json/.tmx -> MapPackage 변환, 내장 맵을 .rtsmap으로 재배포
8. ReplayLog/Save를 mapPath -> {uuid, revision, contentHash}로 전환

완료 기준:
[ ] 4인 맵이 로드되고 각 슬롯이 다른 시작 자원으로 시작한다
[ ] 물/절벽/숲이 시각적으로 구분되고 길찾기·시야가 지형을 따른다
[ ] 변환된 portfolio.rtsmap의 초기 worldHash가 portfolio.tmx와 동일하다
```

### 후속: 계층적 A* (HPA\*)

지형 레이어가 들어온 **뒤에** 합니다 ([ADR-0010](adr/0010-pathfinding-strategy.md)).
지금은 이동 비용이 전부 1이라 클러스터 그래프의 가치를 검증할 수 없습니다.
`terrain.bin`의 `moveCost`가 실제로 달라진 뒤에야 의미가 생깁니다.

---

## Phase 3. 리팩터링 트랙 B — 규칙 계층 분해

**Lua를 얹기 전에 반드시 끝냅니다.** 105 KB짜리 매니저에 트리거 훅을 박으면
파일이 150 KB가 되고 결정론 감사가 불가능해집니다.

Phase 1.3에서 구현 파일을 기계적으로 쪼개 두었고 1.5에서 컴포넌트가 나왔으므로,
여기서는 **그 경계를 진짜 클래스로 승격**하는 작업이 됩니다.

> 2026-12-23: 시스템 분리는 `origin/master` 통합으로 끝났습니다(위치는 `game/game/systems/`, ADR-0013).
> 남은 것은 `GameLogicManager.cpp`(29 KB) 축소, 인터페이스 분할, 아래 (a) 와 (b), `game/scenario/` 입니다.

```text
목표:
  core/rules/
    EconomySystem       자원 획득/소비/인구
    CombatSystem        타겟팅/사거리/투사체/스플래시
    ProductionSystem    생산 큐/스폰/rally
    ConstructionSystem  배치 검증/건설 진행
    OrderSystem         명령 큐/재타겟/자동획득
    MovementSystem      Unit에 남아 있던 이동 로직 흡수
  game/scenario/  ScenarioController (승패 프리셋 + 트리거 실행)
  game/ai/        AiController (프로필 데이터 기반)
  game/game/      GameLogicManager = 조립 + 라우팅만 (목표 20 KB 이하)

인터페이스 분할도 여기서:
  IGameElement / IDamageable / IMovable / IAttacker / IGatherable / IProducer / IDropOff
  -> 컴포넌트가 나오기 전에는 무엇을 떼어낼지 알 수 없으므로 Phase 1 이후다.

핵심 규칙:
  시스템은 서로를 직접 호출하지 않고 틱 내 고정 순서로 실행된다.
  분해하면서 순서를 바꾸면 해시가 바뀐다.

함께 하는 것:
  (a) 틱 2단계화 — 의도 수집(월드 읽기 전용) / 일괄 적용   ADR-0008
      현재 Unit::updateAttack이 target->takeDamage()를 즉시 호출하므로
      같은 틱에 서로 죽일 만큼 때려도 먼저 tick된 쪽만 이긴다
      = 먼저 생성된 유닛(낮은 EntityId)이 항상 이긴다.
      2단계로 바꾸면 상호 격추가 성립하고 순회 순서가 게임 규칙에서 분리된다.
      -> 시스템을 쪼개면서 같이 한다. 따로 하면 같은 파일을 두 번 훑는다.
      -> 이건 의도된 게임 변경이므로 골든 해시를 갱신한다.

  (b) 그룹 경로 공유 — MovementSystem 정리와 함께           ADR-0010
      같은 틱에 같은 목적지를 받은 유닛을 묶어 대표 경로를 한 번만 계산한다.
      50기 명령이 A* 50회에서 1회 + 국소 계산으로 줄어든다.

완료 기준:
[ ] GameLogicManager.cpp < 20 KB
[ ] 각 시스템이 GameWorld + 시스템 하나만으로 단위 테스트 가능
[ ] 분해 자체(2단계화 제외)의 전후 90틱 worldHash 동일
[ ] 2단계화 후 상호 격추가 성립한다 (단위 테스트)
```

---

## Phase 4. Lua 트리거

계약: [05. 트리거 스크립팅](05-SCRIPTING.md)

```text
1. external/에 Lua 5.4 vendoring. 커스텀 allocator + 인스트럭션 훅.
2. core/script/ScriptVm     샌드박스, 표준 라이브러리 화이트리스트
3. core/script/ScriptApi    rts.* 바인딩. 인자/반환은 정수 또는 문자열만.
4. core/script/ScriptState  엔진 소유 지속 상태. Save/Load/WorldHash에 포함.
5. ScenarioController가 틱 고정 시점에 트리거 평가 -> LogicCommand 발행
6. 내장 승패 프리셋을 엔진 내장 Lua로 구현 (코드 경로 단일화)
7. 결정론 회귀 테스트 추가

완료 기준:
[ ] 맵의 scripts/main.lua가 유닛 생성 / 승패 / 메시지를 제어한다
[ ] 트리거가 개입한 매치의 리플레이가 divergence 없이 재생된다
[ ] Save/Load 후 트리거 상태(웨이브 카운터 등)가 이어진다
```

---

## Phase 5. 내장 맵 에디터

설계: [07. 맵 에디터](07-EDITOR.md)

```text
구현 순서:
1. EditorScene 껍데기 + 맵 로드/저장   <- 라운드트립 불변식을 먼저 통과시킨다
2. 지형 브러시 + 타일셋 팔레트 + 레이어 토글
3. 엔티티 배치 + 인스펙터
4. 플레이어 슬롯 패널
5. 영역 편집
6. 테스트 플레이 + 결정론 자가 진단
7. 검증 패널
8. 스크립트 편집기
9. 트리거 마법사
10. 룰셋 오버레이 편집기

완료 기준:
[ ] 에디터만으로 새 맵을 만들어 저장 -> 게임에서 로드 -> 완주할 수 있다
[ ] 저장 -> 로드 -> 저장 라운드트립에서 contentHash가 보존된다
```

---

## Phase 6. Steam / 워크샵 / 출시

```text
- Steamworks SDK 연동: 초기화, 클라우드 세이브
- UGC: 맵 업로드(preview + 태그 + 설명), 구독 맵 자동 로드, revision 갱신
- 구독 맵 경로를 맵 목록에 병합, contentHash로 중복 제거
- 설정 화면: 해상도 / 볼륨 / 키 바인딩
- 크래시 리포팅, 로그 수집
- ✅ 맵 선택 화면 (data/maps.json, 2026-12-28)
- 스토어 자산: 트레일러, 스크린샷, 설명, 게임플레이 GIF

프레젠테이션 개선 (시뮬레이션 무관 — 언제든 먼저 해도 됨):
- 틱 간 렌더 보간. 30Hz를 그대로 그리면 고주사율 화면에서 끊겨 보인다.
  ViewModel이 이전/현재 틱 위치를 lerp한다. 보간 결과는 시뮬레이션으로 되돌아가지 않는다.
  ([02. 아키텍처](02-ARCHITECTURE.md) 7.1)
- 게임 속도 설정. dt가 아니라 틱 간격(sleep_until)만 바꾼다. ([02](02-ARCHITECTURE.md) 7.2)
- 리플레이에 simVersion 기록. 옛 리플레이의 divergence를 버그와 구분한다.
  ([03. 결정론](03-DETERMINISM.md) 6장)

흡수되는 잔여 UX 항목:
- ~~RallyPoint 월드 마커 표시~~ (2026-12-26 완료)
- InvalidCommand 공통 피드백 (사운드 / 커서 / HUD 힌트)
- ~~우클릭 resolver 정리 (미완성 아군 건물 = build/repair, 완성 = rally/repair)~~ (2026-12-27 완료)
- 합성 톤을 실제 사운드 에셋으로 교체
- 밸런스 QA (01-GAME-DESIGN 10장의 미해결 과제)
```

체크리스트: [11. 빌드와 배포](11-BUILD-AND-RELEASE.md) 8장.

---

## 2. 범위 밖 (의도적)

```text
멀티플레이어 (lockstep)
  결정론 규약을 지키면 열려 있다. float 마이그레이션(A7)이 선행 조건.
  커맨드 추상화 · WorldHash · 리플레이가 이미 토대다.

캠페인 / 시나리오 진행
  Lua 트리거가 들어가면 미션 하나는 만들 수 있다.
  미션 간 진행 저장과 브리핑 UI가 추가로 필요하다.

업그레이드 / 연구 콘텐츠
  2026-12-28 범위 안으로 옮김. 여섯 진영의 9단계다. (20-SIX-FACTIONS-PLAN 6장)

맵이 완전히 새 아트를 들고 오는 수준의 모드 지원
  Phase 1.7이 끝나면 스탯은 가능하다. 스프라이트까지는 추가 설계가 필요하다.
```

---

## 3. 지금 착수할 티켓

```text
1. [Phase 0] 문서 세트 재작성                                      -> 2026-09-21 완료
2. [Phase 0] rts_sim_check 하네스 + CTest 4종 + .gitignore          -> 2026-09-21 완료
3. [Phase 0] 빌드 -> --repeat 확인 -> 골든 해시 기록                 -> 2026-09-21 완료
4. [Phase 0] 커밋된 빌드 부산물 제거 (git rm --cached)               -> 2026-09-21 완료
5. [Phase 1.1] 죽은 ECS 스텁 제거                                    -> 2026-09-21 완료
6. [Phase 1.2] UnitType:: 출현 전수 조사 -> 13-ROLE-SURVEY.md         -> 2026-09-21 완료
7. [Phase 1.3] GameLogicManager.cpp 기계적 TU 분할                   -> 2026-09-21 완료
8. [Phase 1.4] 역할 치환 4종 + 표시 2종, isWorker() 삭제            -> 2026-09-21 완료 (해시 동일 확인)
9. [Phase 1.5a] GatherComponent 타입 분리 + 접근자 집약               -> 2026-09-21 완료 (해시 동일)
10. [Phase 1.5b] GatherComponent 를 std::optional 로                   -> 2026-09-21 (빌드 검증 2026-12-23)
11. [Phase 1.5c] BuildComponent (능력형, optional)                     -> 2026-09-21 (빌드 검증 2026-12-23)
12. [Phase 1.4g] 건물 역할 치환 (isMainBuilding · producesArmy)        -> 2026-09-21 (빌드 검증 2026-12-23)
13. [Phase 1.6a] TypeId 도입 (순수 추가 · enum 그대로)                 -> 2026-09-21 (빌드 검증 2026-12-23)
14. [Phase 1.6b] DataRegistry 에 TypeId 주소 지정 + enum 다리          -> 2026-09-21 (빌드 검증 2026-12-23)
15. [Phase 1.6c-1] worldHash · 세이브의 타입 식별자를 문자열 id 로 (★ simVersion 2)
                                                                      -> 2026-09-21 (골든 재기록 2026-12-23)
16. [Phase 1.6c-2] 리플레이 명령의 타입 식별자 문자열화                 -> 2026-09-21 (빌드 검증 2026-12-23)
                   (읽기가 옛 포맷도 받으므로 simVersion 을 올리지 않는다)
17. [Phase 1.6c-3] 모델이 자기 TypeId 를 든다 + Unit(TypeId) 생성자      -> 2026-09-21 (빌드 검증 2026-12-23)
18. [Phase 1.6c-4] 유닛 저장 키를 TypeId 로 — enum 없는 새 id 등록    -> 2026-09-21 (빌드 검증 2026-12-23)
19. [Phase 1.6c-5] 건물·자원 저장 키도 TypeId 로                       -> 2026-09-23 (빌드 검증 2026-12-23)
20. [Phase 1.6d-1] 스프라이트·아이콘 키를 id 기반으로 (표현 계층)      -> 2026-09-23 (빌드 검증 2026-12-23)
21. [Phase 1.6d-2] produces 를 TypeId 벡터로                            -> 2026-12-26 완료
22. [Phase 1.6d-3] 유닛의 맵 배치·생산 명령·세이브·리플레이를 id 기반으로  -> 2026-12-26 완료
                   ★ 새 유닛이 실제로 화면에 선다
23. [Phase 1.6d-4] 건물도 같게: 맵 배치·건설 명령·requirements·메뉴·AI   -> 2026-12-26 완료 (자원은 아직 enum)
16. [Phase 1.6d] seedDefaults 하드코딩을 JSON 으로 · enum 제거
17. [Phase 1.5d] Combat / Movement / Order 묶기 (그룹형, 값)            Phase 3 직전으로 미룸

별도 트랙 (작고 독립적 — 위 순서에 끼워 넣어도 됨):
A. [Phase 1.0] LogicCommand에 executeAtTick 추가 + 스케줄 큐            ADR-0009
B. [프레젠테이션] ViewModel 틱 간 보간         -> 2026-09-21 완료 (유닛 · 투사체)
C. [프레젠테이션] 리플레이 simVersion 기록                -> 2026-09-21 완료
D. [통합] origin/master 와 합치기 (ADR-0013, ★ simVersion 3)  -> 2026-12-23 완료
E. [버그] 유닛이 영원히 멈추는 버그 A · B · I (★ simVersion 4)  -> 2026-12-24 완료 (14 문서 2.2절)
F. [버그] 건물을 치는 근접 유닛 일부가 놀던 버그 C (★ simVersion 5)  -> 2026-12-24 완료 (14 문서 2.2절)
G. [버그] 공격하러 가는 유닛이 물 · 벽을 통과하던 버그 L (★ simVersion 6)  -> 2026-12-24 완료 (14 문서 2.2절)
```

B와 C는 시뮬레이션을 건드리지 않으므로 골든 해시가 바뀌지 않습니다.
리팩터링 구간에 끼워 넣어도 회귀 판정을 흐리지 않는 유일한 항목들입니다.

**2~3번이 안전망입니다. 5번 이후는 3번이 끝나기 전에 시작하지 않습니다.**

6번(특성화 조사)이 트랙 A 전체의 설계이므로, 코드를 바꾸지 않는 이 단계에 시간을 충분히 씁니다.

---

## 4. 리스크

| 리스크 | 영향 | 완화 |
|---|---|---|
| **Phase 1이 길어진다** | enum 치환이 150 KB에 걸쳐 있어 중간에 지치면 반쯤 전환된 상태로 굳는다 | 역할 단위로 쪼개 커밋. 어댑터를 유지해 "절반만 전환된 상태도 출하 가능"하게 |
| **해시 회귀를 늦게 발견** | 어느 커밋이 동작을 바꿨는지 추적 불가 | Phase 0을 먼저. 커밋마다 해시 검증 |
| **Lua 결정론 위반** | 워크샵 맵의 리플레이가 깨진 뒤에야 발견 | 에디터 테스트 플레이의 자가 진단 (07-EDITOR 7장) |
| **float 잔재 (A7)** | 기기 간 재현성 없음 | 1차 출시(싱글)에서는 허용. 신규 코드는 금지 |
| **워크샵 악성 입력** | 크래시, 무한 루프, 파일 접근 | 샌드박스 + 예산 + 검증. 로더 실패는 항상 "거부" |
| **에디터에 필요한 위젯을 직접 만들어야 함** | 노드 그래프류가 어렵다 | 1차는 텍스트 + 마법사로 범위 고정 |
| **범위 확장** | 캠페인·멀티가 끼어들면 출시가 밀린다 | 1차 범위 고정. 단 설계는 둘 다 열어둔다 |
| **2단계 틱이 해시 회귀를 흐린다** | Phase 3에서 "분해 때문인지 2단계화 때문인지" 구분 불가 | 분해를 먼저 끝내 해시 동일을 확인한 뒤, 별도 커밋으로 2단계화하고 골든 해시를 갱신 |

# 13. 역할 조사 (Phase 1.2 산출물)

> **참조 문서.** `UnitType::` / `BuildingType::` / `ResourceType::` 의 **모든 출현**을
> "이 코드가 실제로 알고 싶었던 것"으로 번역한 결과입니다.
>
> 이 목록이 곧 [06. 데이터 스키마](06-DATA-SCHEMA.md)에 추가할 속성 목록이자
> [02. 아키텍처](02-ARCHITECTURE.md) 5.5의 컴포넌트 목록입니다.
> 셋이 일치하지 않으면 경계가 잘못 그어진 것입니다.

조사 기준: 2026-09-21 소스 · `src/` `include/` `tests/` 전수

---

## 1. 규모 — 예상보다 작다

```text
enum 리터럴 (UnitType:: 등)   75곳 / 13개 파일
접근자 호출 (isWorker 등)      57곳 / 10개 파일
                              ────────────────
                              132곳
```

| 파일 | 리터럴 | 접근자 | 합 |
|---|---:|---:|---:|
| `src/game/game/GameLogicManager.cpp` | 14 | 27 | **41** |
| `src/game/game/GameUIManager.cpp` | 10 | 10 | **20** |
| `include/core/data/UnitStaticData.hpp` | 9 | — | 9 |
| `include/core/data/BuildingStaticData.hpp` | 8 | — | 8 |
| `src/core/map/MapLoader.cpp` | 8 | — | 8 |
| `src/core/model/Unit.cpp` | 2 | 7 | 9 |
| `src/core/model/Building.cpp` | 5 | — | 5 |
| `include/core/data/ResourceStaticData.hpp` | 5 | — | 5 |
| `src/core/world/GameWorld.cpp` | — | 5 | 5 |
| `src/core/viewmodel/*.cpp` | 7 | 2 | 9 |
| `tests/rts_headless_smoke.cpp` | 6 | — | 6 |
| 기타 (SelectionSystem, CollisionSystem, Unit.hpp, Building.hpp) | 1 | 6 | 7 |

**[02. 아키텍처](02-ARCHITECTURE.md)와 로드맵이 "150 KB 전반에 흩어져 있다"고 적은 것은
과장이었습니다.** 실제로는 두 매니저에 61곳(46%)이 몰려 있고 나머지는 데이터·직렬화·매핑입니다.
Phase 1.4의 작업량 추정을 그만큼 낮춰 잡아도 됩니다.

가장 많이 쓰이는 값:

```text
TownHall 17  ·  Barracks 14  ·  Worker 11  ·  Warrior 10
Gold      8  ·  Archer    7  ·  Wood     6  ·  Marine   6
```

---

## 2. 유닛 역할

### 2.1 `isWorker()` — 하나가 아니라 넷이다

25번 호출되는데, **묻는 질문이 넷으로 갈립니다.** 이것이 이 조사의 핵심 발견입니다.

| 질문 | 출현 | 제안 속성 |
|---|---|---|
| **채집할 수 있는가** | `GameLogicManager` 584, 627, 981, 2170, 2219 · `Unit.cpp` | `canGather` |
| **건설할 수 있는가** | `GameLogicManager` 1428 · 건설 명령 경로 | `canBuild` |
| **idle 자동 교전을 하는가** | `GameLogicManager` 890 (`handleIdleAutoAcquire` 스킵 목록) | `autoAcquiresTargets` |
| **병력으로 집계되는가** | `GameLogicManager` 1204, 2000, 2014, 2264, 2281, 2297, 2314, 2333 | `countsAsArmy` |

`944`는 `workersOnly` 플래그를 통한 명령 필터링으로, 결국 "그 명령이 요구하는 능력이 있는가"이므로
`canGather` / `canBuild`로 환원됩니다.

**중요:** 일꾼은 `attackDamage 4`, `attackRange 48`을 갖고 있어 **명령하면 공격합니다.**
즉 "일꾼 = 전투 불가"가 아닙니다. 구분해야 하는 것은 세 가지입니다.

```text
공격 가능한가          -> CombatComponent 보유 여부.  일꾼도 보유한다.
스스로 교전을 시작하나  -> autoAcquiresTargets.        일꾼은 false.
병력 수에 세는가        -> countsAsArmy.               일꾼은 false.
```

기존 `isWorker()` 하나로 이 셋을 다 대신하고 있었기 때문에,
"공격력 있는 비전투 유닛"이나 "채집하는 전투 유닛"을 데이터로 만들 수 없었습니다.

> 현재 콘텐츠에서는 `autoAcquiresTargets`와 `countsAsArmy`가 항상 같은 값입니다.
> 하나로 합쳐도 지금은 동작이 같습니다. 그래도 나누는 것을 권합니다 —
> "민병대(공격하지만 병력으로 안 셈)" 같은 것이 나오는 순간 다시 쪼개야 하고,
> 그때는 이미 여러 곳에서 쓰이고 있을 것입니다. 나누는 비용은 지금이 가장 쌉니다.

### 2.2 순수 조회 키 (역할 아님)

```text
GameLogicManager 1203   registry.unit(unit->unitType()).foodCost
GameUIManager    660    unitStaticDataFor(unit->unitType()).portrait
```

데이터를 꺼내는 키일 뿐입니다. `TypeId`로 바뀌기만 하면 됩니다.

### 2.3 직렬화 — ★ 주의가 필요한 곳

```text
GameLogicManager 1632   entity["type"] = static_cast<int>(u->unitType());   // saveGame
GameLogicManager 1637   entity["type"] = static_cast<int>(b->buildingType());
GameUIManager     659   portrait.unitTypeId     = static_cast<int>(...);    // 렌더 커맨드
GameUIManager     665   portrait.buildingTypeId = static_cast<int>(...);
```

**세이브 파일에 enum 인덱스가 그대로 들어갑니다.**

지금도 잠재적 버그입니다 — `enum class UnitType { Marine, Warrior, Archer, Worker }`에서
값 하나를 앞에 끼워 넣으면 **기존 세이브 파일이 조용히 다른 유닛으로 복원됩니다.**
Phase 1 이전이라도 enum 순서는 건드리지 않는 편이 안전합니다.

TypeId 전환 시:
- 세이브는 `"type": "worker"` 문자열로 → **세이브 포맷 버전 v2 → v3**, 옛 세이브 마이그레이션 필요
- 렌더 커맨드의 `unitTypeId:int`는 아이콘 경로 문자열이나 스프라이트 키로 대체
  (렌더 계층이 타입 id를 알 이유가 없습니다 — [02](02-ARCHITECTURE.md) 3장의 레이어 규칙)

---

## 3. 건물 역할

| 현재 표현 | 출현 | 실제 질문 | 제안 |
|---|---|---|---|
| `== TownHall` | GLM 1971 (`findTownHall`), 2028 (`countTownHalls`), GUI 1064 | **주요 건물인가** — AI 기준점 · 승패 판정 · 카메라 센터링 | `tags: ["main_building"]` |
| `== TownHall` | GLM 2188 | 일꾼을 생산하는가 | `produces`에 `canGather` 유닛 포함 |
| (드롭오프 탐색) | `findClosestDropOffFor` | 자원 반납 지점인가 | `isDropOff` ✅ **이미 데이터에 있음** |
| `== Barracks` | GLM 1985 (`findBarracks`), 2087, 2103 (AI 건설) | **AI가 병력을 뽑는 건물** | AI 프로필 `productionBuildings` |
| `defaultUnitFor(type)` | GLM 1153, 1369, 2193 | 이 건물의 기본 생산 유닛 | `produces.front()` ✅ **이미 데이터에 있음** |
| 하드코딩 목록 | GUI 767–768 | 지을 수 있는 건물 목록 | 룰셋에서 유도 |
| `m_pendingBuildType = Barracks` | GUI 255 | UI 기본 선택값 | 룰셋 첫 항목 또는 설정 |

`isDropOff`와 `produces`가 **이미 좋은 선례**입니다. 나머지도 같은 형태로 만들면 됩니다.

`findTownHall`은 이름과 달리 세 가지 목적으로 쓰입니다(AI 공격 목표, 승패 집계, 카메라).
`main_building` 태그로 바꾸면 맵이 "이 맵에서는 성채가 주요 건물"이라고 정할 수 있습니다.

---

## 4. 자원 역할

```text
GameLogicManager 666/669   switch (ResourceType) { Gold: r.gold += n;  Wood: r.wood += n; }
GameLogicManager 2226      적 AI가 wood < 120 이면 Wood, 아니면 Gold 를 캔다
```

첫 번째가 구조적 걸림돌입니다. `PlayerResourceState`가 `gold`, `wood`를 **필드로** 갖고 있어
새 자원(예: 식량·석유)을 데이터로 추가할 수 없습니다.

```cpp
// 현재
struct PlayerResourceState { int gold; int wood; int foodUsed; int foodCapacity; int army; };

// 목표
struct PlayerResourceState {
    std::map<TypeId, int> stock;    // 순회는 TypeId 정렬 — 03-DETERMINISM 4.2
    int foodUsed, foodCapacity, army;
};
```

**이것은 worldHash와 세이브 포맷을 함께 건드립니다.** Phase 1의 다른 항목보다 파급이 크므로
**Phase 2(맵 패키지)로 미루는 것을 권합니다** — 어차피 맵이 슬롯별 시작 자원을 정의할 때
같은 구조를 건드리게 됩니다.

두 번째(AI의 금/목재 선택)는 AI 프로필 데이터로 갑니다.

---

## 5. 그냥 사라지는 것

```cpp
// GameUIManager.cpp 171-182
case ::rts::UnitType::Marine:  return "lancer";
case ::rts::UnitType::Warrior: return "warrior";
case ::rts::UnitType::Archer:  return "archer";
case ::rts::UnitType::Worker:  return "worker";
case BuildingType::TownHall:   return "town_hall";
case BuildingType::Barracks:   return "barracks";
```

**enum을 문자열로 되돌리는 코드입니다.** TypeId가 들어오면 통째로 사라집니다.
게다가 `DataRegistry::unitSpriteSet()`이 이미 같은 매핑을 데이터로 갖고 있어
(`archer` → `lancer`) 이 switch는 지금도 중복입니다.

---

## 6. 산출물 — 세 목록

### 6.1 StaticData에 추가할 속성

```jsonc
// UnitStaticData
"canGather":            bool   // 채집 능력
"canBuild":             bool   // 건설 능력
"autoAcquiresTargets":  bool   // idle 시 스스로 교전을 시작하는가
"countsAsArmy":         bool   // 병력 수에 집계되는가

// BuildingStaticData
"tags":                 string[]  // ["main_building"] 등
"isDropOff":            bool      // ✅ 이미 있음
"produces":             string[]  // ✅ 이미 있음
```

### 6.2 추출할 컴포넌트

```text
Unit
  MovementComponent    모든 유닛
  OrderComponent       모든 유닛
  VisionComponent      모든 유닛 (sightRange)
  CombatComponent      공격 스탯이 있는 유닛 — 일꾼 포함
                         내부 플래그: autoAcquiresTargets, countsAsArmy
  GatherComponent      canGather               (optional)
  BuildComponent       canBuild                (optional)

Building
  ProductionComponent  produces 가 비어 있지 않음   (optional)
  DropOffComponent     isDropOff                   (optional)
  SupplyComponent      providesSupply > 0          (optional)
  ConstructionComponent 건설 진행 상태
```

### 6.3 데이터가 능력을 정한다

```jsonc
"worker": {
  "components": ["move", "order", "vision", "combat", "gather", "build"],
  "combat": { "damage": 4, "range": 48,
              "autoAcquiresTargets": false, "countsAsArmy": false }
},
"warrior": {
  "components": ["move", "order", "vision", "combat"],
  "combat": { "damage": 12, "range": 80,
              "autoAcquiresTargets": true,  "countsAsArmy": true }
}
```

### 6.4 일치 검사

| 속성 (6.1) | 컴포넌트 (6.2) | 일치 |
|---|---|---|
| `canGather` | `GatherComponent` | ✅ |
| `canBuild` | `BuildComponent` | ✅ |
| `autoAcquiresTargets` | `CombatComponent` 내부 플래그 | ✅ |
| `countsAsArmy` | `CombatComponent` 내부 플래그 | ✅ |
| `isDropOff` | `DropOffComponent` | ✅ |
| `produces` | `ProductionComponent` | ✅ |
| `providesSupply` | `SupplyComponent` | ✅ |
| `tags` | — (컴포넌트 아님, 순수 라벨) | ⚠️ |

`tags`만 컴포넌트에 대응하지 않습니다. 정상입니다 — 능력이 아니라 **식별 라벨**이고,
트리거([05](05-SCRIPTING.md))와 승패 프리셋([04](04-MAP-FORMAT.md) 3.3)이 참조하는 대상입니다.
엔티티 인스턴스의 `tag`와 같은 층위입니다.

---

## 7. 1.4 치환 순서 (역할 하나 = 커밋 하나)

의존이 적고 출현이 적은 것부터. 각 커밋마다 골든 해시 검증.

```text
1. canGather            5곳   -> 2026-09-21 완료 (1.4a)
2. canBuild             3곳   -> 2026-09-21 완료 (1.4b) firstSelectedWorker -> firstSelectedBuilder
3. autoAcquiresTargets  1곳   -> 2026-09-21 완료 (1.4c)
4. countsAsArmy         8곳   -> 2026-09-21 완료 (1.4d)
   표시용 3곳            -> 2026-09-21 완료 (1.4e) 스프라이트 키 = canGather,
                              HUD 종류 = canBuild || canGather
   isWorker() 삭제       -> 2026-09-21 완료 (1.4f) 경고 0건 확인 후 선언/정의 제거.
                              타입을 직접 묻는 함수가 Unit 에서 사라졌다.
5. isDropOff            (이미 데이터) 남은 호출부 없음 - 확인 완료
6. isMainBuilding       4곳   -> 2026-09-21 완료 (1.4g)
   producesArmy         4곳   -> 2026-09-21 완료 (1.4g) "바락인가" 대신.
                              별도 플래그가 아니라 produces + countsAsArmy 에서 파생
7. AI 프로필로 이관      6곳   Barracks 하드코딩 + 금/목재 선택 + 일꾼 상한
8. 스프라이트셋 switch 제거 6곳  DataRegistry::unitSpriteSet 으로 통합
9. 직렬화 문자열화       4곳   ★ 세이브 포맷 v3. 별도 커밋으로.
10. PlayerResourceState  2곳   ★ Phase 2로 이관 권장 (4장 참조)
```

9번과 10번은 다른 것들과 성격이 다릅니다 — **저장 포맷과 해시를 바꾸므로
리팩터링 커밋이 아니라 의도된 변경**입니다. 골든 해시를 갱신하고 `simVersion`을 올립니다.

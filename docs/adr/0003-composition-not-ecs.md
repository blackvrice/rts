# ADR-0003. 조합은 쓰되 전면 ECS로 가지 않는다

- 상태: **Accepted**
- 날짜: 2026-09-21
- 관련: [02. 아키텍처](../02-ARCHITECTURE.md) 5장, [ADR-0004](0004-typeid-over-enum.md)

## 맥락

현재 모델은 상속 기반입니다.

```text
IElement → IGameElement → Unit / Building / ResourceNode / Projectile
```

두 가지 문제가 있습니다.

```text
1. IGameElement가 뚱뚱하다.
   moveTo · patrol · attack · gather · build · cast · tryGather · resourceType 을
   전부 선언해 모든 파생 클래스가 떠안는다.
   결과: Unit에 build(){} / cast(){} 빈 override, ResourceNode가 attack()을 강제 구현.

2. Unit이 God 객체다.
   멤버 40개 이상. 이동 · 전투 · 채집 · 건설 · 순찰 · 명령 큐 · 스탯 · 주입 콜백이 한 클래스에.
   Warrior 인스턴스도 WorkerGatherState를 들고 다닌다.
```

그리고 **맵이 유닛을 정의하려면 능력이 타입에 고정되어 있으면 안 됩니다.**

저장소에는 이미 버려진 ECS 시도가 세 군데 있습니다 — `core/ecs/Registry.hpp`(미사용),
`core/entity/UnitEntity.hpp`·`BuildingEntity.hpp`(컴파일조차 안 됨).

## 결정

**컴포넌트 보유(composition)까지만 갑니다. 전면 ECS(SoA 컴포넌트 배열 + 시스템 쿼리)로 가지 않습니다.**

```text
Unit (셸: EntityId, team, position, hp, action, staticData 참조)
 ├─ MovementComponent · CombatComponent · OrderComponent · VisionComponent
 └─ GatherComponent · BuildComponent    (std::optional)
```

`std::optional<T>` 보유 → **컴포넌트의 유무 = 능력의 유무**.
어떤 컴포넌트를 갖는지는 데이터(`units.json`의 `components` 목록)가 정합니다.

인터페이스도 함께 쪼갭니다: `IDamageable` / `IMovable` / `IAttacker` / `IGatherable` / `IProducer`.

버려진 ECS 잔재는 **제거합니다.**

## 근거

### 조합으로 가는 이유

```text
1. enum 제거(ADR-0004)와 같은 작업이다.
   "unitType() == Worker"를 지우려면 그 자리를 "채집 능력이 있는가"가 대신해야 하고,
   그게 곧 컴포넌트의 유무다. 따로 하면 같은 파일을 두 번 고친다.

2. 데이터가 능력을 정의할 수 있게 된다. 요구사항 1의 "Unit Setting"이 여기서 성립한다.

3. Unit::RuntimeState가 이미 이 묶음의 직렬화 뷰다.
   save/load 코드가 오히려 단순해진다.

4. 시스템이 소유할 데이터 경계가 분명해진다. Phase 3(규칙 계층 분해)의 전제가 된다.
```

### 전면 ECS로 가지 않는 이유

```text
1. 규모가 맞지 않는다.
   ECS의 캐시 지역성 이득은 엔티티 수천~수만에서 의미가 있다.
   이 게임은 한 판에 수백 규모다.

2. 실제 병목은 다른 곳이었다.
   256x256 맵에서 틱이 3.1초 멈춘 원인은 A*의 동적 장애물 질의가
   매번 전체 엔티티를 선형 탐색한 것이었다. 점유 그리드 캐시로 30ms 미만이 되었다.
   -> 캐시 미스가 아니라 알고리즘 복잡도 문제였다.

3. 비용이 결정론 재검증이다.
   worldHash · save/load · replay를 전부 다시 맞춰야 한다.
   이 프로젝트에서 가장 지키기 까다로운 불변식을 건드리는 대가로
   측정되지 않은 성능 이득을 사는 거래다.

4. 되돌릴 수 없는 결정이 아니다.
   컴포넌트 구조 위에서 나중에 SoA로 가는 것은 가능하다.
   반대로 ECS로 먼저 가면 되돌리기 어렵다.
```

## 결과

### 얻는 것

- 능력이 데이터로 결정됨.
- `Unit`이 얇아지고 컴포넌트별로 테스트 가능.
- 빈 override와 억지 구현이 사라짐.
- 결정론 불변식을 건드리지 않고 진행 가능 (상태를 옮기기만 하므로).

### 포기하는 것

- **캐시 지역성 이득을 얻지 못합니다.** 엔티티 수가 수천 규모로 커지면 다시 고민해야 합니다.
- `std::optional` 보유는 유닛 하나의 메모리를 약간 키웁니다(모든 컴포넌트 슬롯을 갖지는
  않지만 optional 오버헤드가 있음). 수백 규모에서는 무의미합니다.
- "진짜 ECS 아니네"라는 아쉬움.

### 위험

컴포넌트로 상태를 옮기면서 **필드 순서나 float 연산 순서가 바뀌면 worldHash가 달라집니다.**
추출 순서를 `GatherComponent`(상태만 이동, 연산 불변)부터 시작해 해시 검증의 시험대로 삼습니다.

## 대안

### A. 현 상태 유지 (상속 God 객체)

- 구현량 0
- 맵이 유닛을 정의할 수 없음 → 요구사항 1이 성립하지 않음
- 기각

### B. 전면 ECS (entt 등 라이브러리 도입)

- 성능·확장성 최고
- 결정론 재검증 비용, 순회 순서 보장 필요, 전면 재작성
- 기각 사유: 위 "가지 않는 이유" 1~4

### C. 직접 만든 ECS (`core/ecs/Registry.hpp`를 살림)

- 이미 파일이 있음
- `unordered_map` 기반이라 **순회 순서가 비결정적** → 이 프로젝트에서 그대로 쓰면 안 됨
- 쓰려면 dense array + 정렬 순회로 다시 작성해야 함 = 사실상 신규 개발
- 기각. 파일은 **제거**한다.

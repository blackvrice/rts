# 09. 코딩 규칙

> **규범 문서.** 리뷰에서 이 문서를 근거로 변경을 되돌릴 수 있습니다.
> 결정론 관련 규칙은 [03](03-DETERMINISM.md)이 상위입니다.

---

## 1. 언어와 스타일

```text
표준:    C++23
들여쓰기: 스페이스 4
중괄호:  함수·클래스는 같은 줄에 여는 중괄호 (기존 코드 관습)
줄 길이: 120자 권장
인코딩:  UTF-8. 새 파일에 BOM을 넣지 않는다.
```

기존 파일 중 BOM이 있는 것들이 있습니다. 건드리는 김에 제거하되, BOM 제거만을 위한
커밋은 만들지 않습니다(diff 노이즈).

### 네이밍

| 대상 | 형식 | 예 |
|---|---|---|
| 네임스페이스 | `lower_snake` 중첩 | `rts::core::model` |
| 클래스 / 구조체 | `PascalCase` | `GameWorld`, `UnitStaticData` |
| 함수 / 메서드 | `camelCase` | `updateMove`, `worldHash` |
| 멤버 변수 | `m_camelCase` | `m_entityId`, `m_attackPhase` |
| 지역 / 파라미터 | `camelCase` | `targetPosition` |
| 상수 | `kPascalCase` | `kLogicTickHz`, `kRepathInterval` |
| enum class 값 | `PascalCase` | `ActionType::Gather` |
| 파일 | 클래스명과 동일 | `GameWorld.hpp` / `.cpp` |
| 데이터 id (JSON) | `lower_snake` | `town_hall`, `attack_move` |

마지막 줄이 중요합니다. **JSON의 id는 C++ 식별자가 아닙니다.**
`town_hall`이지 `TownHall`이 아닙니다 — 파일에 직접 쓰이고 제작자가 읽습니다.

---

## 2. 헤더와 구현

```text
- #pragma once 를 쓴다. 인클루드 가드 매크로를 쓰지 않는다.
- 헤더에서는 전방 선언을 우선한다. 구현에서 실제 헤더를 include 한다.
- 인클루드 순서:  (1) 대응 헤더  (2) C++ 표준  (3) 서드파티  (4) 프로젝트
  각 그룹 사이에 빈 줄. 그룹 내부는 알파벳순.
- 프로젝트 인클루드는 저장소 루트 기준 경로를 쓴다.
    #include "core/world/GameWorld.hpp"   O
    #include "../../world/GameWorld.hpp"  X
- 헤더에 무거운 구현을 넣지 않는다. 인라인은 한 줄짜리 접근자 정도.
```

---

## 3. 소유권과 수명

```text
std::unique_ptr   단독 소유. 기본 선택지.
std::shared_ptr   월드가 보유하는 IGameElement 처럼 공유가 불가피한 곳에만.
raw pointer       소유하지 않는 참조. nullptr 가능.
reference         소유하지 않는 참조. 항상 유효.
EntityId          ★ 월드 엔티티를 가리키는 표준 방법
```

### 엔티티 참조 규칙

```text
유닛이 다른 엔티티(공격 대상, 채집 자원, 드롭오프, 건설 현장)를 기억할 때는
반드시 EntityId로 저장하고, 쓰기 직전에 resolver로 해석한다.

이유: 슬롯이 재사용되면 generation이 올라가 옛 핸들이 무효화된다.
      raw pointer나 shared_ptr을 들고 있으면 죽은 대상을 계속 붙잡는다.
```

`shared_ptr`로 타겟을 들고 있으면 **죽은 유닛이 메모리에서 안 사라지는** 문제도 생깁니다.
EntityId는 이 두 가지를 동시에 막습니다.

---

## 4. 결정론 규칙 (요약)

전문은 [03. 결정론 규약](03-DETERMINISM.md). 코드를 쓸 때 기억할 것:

```text
D-1. 측정된 시간을 시뮬레이션에 쓰지 않는다. dt는 항상 kFixedDeltaSeconds.
D-2. 난수를 쓰지 않는다.
D-3. unordered_map / unordered_set 을 순회하지 않는다. 조회만.
D-4. 정렬 비교자에 동점을 남기지 않는다. 마지막에 EntityId를 넣어 전순서를 만든다.
D-5. 포인터 값으로 정렬·비교하지 않는다.
D-6. 시뮬레이션에 새 float 연산을 넣지 않는다. Fixed 또는 정수.
D-7. 새 시뮬레이션 상태는 worldHash와 save/load에 함께 추가한다.
D-8. 파일을 나열해 로드할 때 이름순으로 정렬한다.
D-9. 스레드 결과는 완료 순서가 아니라 고정 순서로 적용한다.
```

---

## 5. 스레드 규칙

```text
1. GameWorld를 쓰는 것은 LogicThread 뿐이다.
2. 락 소유는 씬 레벨에서 한다. 하위 매니저가 중첩 락을 잡지 않는다.
   (비재귀 shared_mutex이므로 재진입하면 데드락이다 — 실제로 겪은 사고다)
3. 락을 잡은 채로 오래 걸리는 계산을 하지 않는다.
   A* 같은 계산은 스냅샷을 떠서 락 밖에서 한다.
4. 렌더·오디오 스레드는 시뮬레이션 상태를 쓰지 않는다.
5. 크로스 스레드 전달은 커맨드 버스로만 한다. 공유 변수를 만들지 않는다.
```

---

## 6. 레이어 규칙

```text
platform -> game -> core   단방향.

core에 있으면 안 되는 것:
  Win32 / Graphoryta / Interforyta 타입, 창 핸들, draw call, 파일 대화상자, 텍스처 객체

core에 있어도 되는 것:
  스프라이트 "키"(문자열), 논리 좌표, RenderCommand (렌더 의도의 데이터 표현)
```

애매하면 이렇게 판단합니다: **headless 테스트에서 컴파일·실행되는가?**
안 되면 `core`에 있으면 안 됩니다.

---

## 7. 주석

`AGENTS.md`의 규칙과 같습니다.

```text
쓴다:
  - 자명하지 않은 로직, 복잡한 조건
  - 좌표 변환 수식 (특히 타일↔월드, 시각 타일↔논리 타일)
  - 게임 규칙의 근거 ("건물 가장자리 기준으로 사거리를 재는 이유")
  - 엔진 고유의 전제 ("이 락은 GameScene이 이미 잡고 있다")
  - 결정론상 중요한 순서 ("이 순서를 바꾸면 해시가 바뀐다")

쓰지 않는다:
  - 자명한 getter/setter
  - 이름으로 이미 분명한 한 줄
  - 코드를 그대로 번역한 주석
```

**"왜"를 쓰고 "무엇"은 코드가 말하게 합니다.**

```cpp
// X — 무엇을 하는지만 말함
// attackTimer를 dt만큼 감소시킨다
attackTimer -= dt;

// O — 왜 그런지 말함
// PreCast 중 이동 명령을 받으면 스윙이 취소된다. FirePoint를 지난 뒤에는
// 데미지가 이미 확정되었으므로 취소하지 않는다.
if (m_attackPhase == AttackPhase::PreCast) { cancelSwing(); }
```

---

## 8. 파일 크기

```text
40 KB 넘음   분할을 검토한다.
80 KB 넘음   분할한다. 새 기능을 추가하기 전에 먼저 쪼갠다.
```

현재 40 KB 초과: `GameUIManager.cpp`(76 KB), `Unit.cpp`(71 KB), `MovementSystem.cpp`. 앞의 둘은 80 KB에 가까우니 새 기능은 `Unit_*.cpp`, `GameUIManager_*.cpp`에 넣는다.

### 기계적 분할

클래스를 쪼개기 어렵다면 **구현 파일만** 나눌 수 있습니다.

아래는 2026-09 에 한 예입니다. 지금은 시스템 클래스로 분리되었습니다([08](08-SOURCE-MAP.md) 4장).

```text
GameLogicManager.cpp
  -> GameLogicManager.cpp            생성자 / update / tick / 라우팅
     GameLogicManager_Combat.cpp
     GameLogicManager_Economy.cpp
     ...
```

같은 클래스의 멤버 함수를 여러 번역 단위에 나눠 정의하는 것뿐이라 **동작이 바뀔 수 없습니다.**
탐색 비용과 증분 빌드 시간이 즉시 개선되고, 나중에 진짜 분리할 경계가 미리 그어집니다.

---

## 9. 에러 처리

```text
- 예외는 초기화 실패(치명적)에만 쓴다. 시뮬레이션 틱 안에서 던지지 않는다.
- 데이터 로딩 실패는 두 종류로 나눈다.
    내장 데이터:  로그 + 기본값 폴백 (게임은 뜬다)
    맵 패키지:    하드 에러 + 사용자에게 사유 표시 (04-MAP-FORMAT 1.1)
- 조용한 실패를 만들지 않는다.
    "실패했지만 아무 일도 안 일어난 것처럼 보이는" 코드가 가장 찾기 어렵다.
- 로그에는 항상 "무엇이" "어디서" "왜"를 넣는다.
    X: "map load failed"
    O: "map load failed: entities[14] type 'wariorr' unknown (mymap.rtsmap)"
```

---

## 10. 테스트

```text
- 새 시뮬레이션 로직에는 headless 테스트를 붙인다.
- 순수 계산(Fixed 수학, 데미지 공식, 검증기)은 단위 테스트로.
- 결정론에 영향을 주는 변경은 해시 회귀 테스트를 통과해야 한다.
상세: 10-TESTING.md
```

---

## 11. 커밋

```text
- 한 커밋 = 한 가지 변경. 리팩터링과 기능 변경을 섞지 않는다.
- 커밋 전에 빌드 + headless 테스트를 돌린다.
- 리팩터링 커밋은 골든 해시가 동일해야 한다.
- 게임을 의도적으로 바꾸는 커밋(밸런스, 규칙)은 골든 해시를 갱신하고
  커밋 메시지에 그 사실을 적는다.
- 작업 단위마다 DEVELOPMENT_LOG.md에 무엇을/왜/어떻게 검증했는지 남긴다.
```

메시지 형식:

```text
<영역>: <무엇을 했는가>

<왜 했는가 — 필요하면>
<어떻게 검증했는가>
```

예:

```text
combat: 건물 footprint 기준으로 사거리 판정

중심-중심 거리로만 재면 footprint가 큰 건물에 유닛이 붙어 있어도
사거리 밖으로 판정되어 공격이 시작되지 않았다. 대상의 attackHitRadius를
사거리에 더해 가장자리 기준으로 판정한다.

검증: 빌드 + smoke 통과. 골든 해시 갱신 (전투 판정 변경이므로 의도된 변화).
```

---

## 12. 리뷰 체크리스트

```text
설계
[ ] 이 기능이 엔진에 있어야 하는가, 맵 데이터에 있어야 하는가 (00-OVERVIEW 1장)
[ ] 레이어 경계를 넘지 않는가
[ ] 플레이어 의도라면 LogicCommand로 표현했는가

결정론
[ ] 4장의 D-1 ~ D-9 를 지켰는가
[ ] 새 상태가 worldHash와 save/load에 들어갔는가
[ ] 틱 내 실행 순서를 바꾸지 않았는가 (바꿨다면 의도적인가)

데이터
[ ] 하드코딩한 수치가 data/로 갈 수 있는 것은 아닌가
[ ] enum 분기가 데이터 질의로 표현될 수 있는 것은 아닌가

품질
[ ] 파일이 40 KB를 넘지 않는가
[ ] "왜"를 설명하는 주석이 필요한 곳에 있는가
[ ] 조용한 실패를 만들지 않았는가
[ ] 테스트를 붙였는가

문서
[ ] 구조를 바꿨다면 08-SOURCE-MAP을 고쳤는가
[ ] 스키마를 바꿨다면 06-DATA-SCHEMA를 고쳤는가
[ ] 결정을 바꿨다면 ADR을 추가했는가
[ ] DEVELOPMENT_LOG.md에 기록했는가
```

---

## 13. 금지 목록 (요약)

한눈에 보는 목록입니다.

```text
X  시뮬레이션에서 측정된 시간 사용
X  시뮬레이션에서 난수 사용
X  unordered_* 순회
X  동점이 남는 정렬
X  포인터 값 비교
X  시뮬레이션에 새 float
X  worldHash에 넣지 않은 새 상태
X  중첩 락
X  core에서 Win32/Graphoryta/Interforyta 참조
X  서드파티 코드 직접 수정
X  조용한 실패
X  80 KB 넘는 파일에 기능 추가
X  리팩터링과 기능 변경을 한 커밋에
```

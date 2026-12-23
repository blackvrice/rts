# ADR-0013. 갈라진 두 개발 갈래를 하나로 합친다

- 상태: **Accepted**
- 날짜: 2026-12-23
- 관련: [ADR-0003](0003-composition-not-ecs.md), [ADR-0004](0004-typeid-over-enum.md), [ADR-0005](0005-safety-net-first.md), [08. 소스 구조 지도](../08-SOURCE-MAP.md)

## 맥락

`8959555` 이후 개발이 두 갈래로 나뉘었다.

- `origin/master` (2026-11): 규칙을 시스템 클래스로 분리, N인 슬롯과 동맹, `MatchConfig`, 세이브 v4, 시나리오 테스트
- `feature/blackvrice-sdks` (2026-09 ~ 12): `TypeId`, 능력 컴포넌트, 결정론 하네스, SFML · ImGui 제거

양쪽이 같은 2,400줄짜리 `GameLogicManager.cpp` 를 다른 방식으로 나눠서 17개 파일이 충돌했다.

## 결정

파일마다 한쪽을 고르지 않고 영역별로 기준을 정한다.

| 영역 | 기준 |
|---|---|
| 규칙과 시스템 구조, 매치 설정, 플레이어 슬롯 | `origin/master` |
| 타입 식별, 능력 판정, 화면 · 오디오 · 빌드 SDK | `feature/blackvrice-sdks` |
| 테스트 | 양쪽 모두 |

- `GameLogicManager_*.cpp` 8개(한 클래스를 파일로만 나눈 것)는 시스템 클래스로 옮기고 지운다.
- 세이브는 v4 의 정확한 왕복에 문자열 타입 id 를 더해 v5 로 올린다. v4 이하도 읽는다.
- 기능 변경은 섞지 않는다. 알려진 버그([14](../14-GAME-COMPLETION-DESIGN.md) 2.2절)도 그대로 둔다.

## 결과

- 적 AI 가 기본으로 공격한다. 예전 `kAiPassive = true` 상수는 `MatchConfig::enemyAiPassive`(기본 `false`)가 되었다.
  개발 중에 끄려면 환경 변수 `RTS_PASSIVE_AI=1` 을 쓴다.
- worldHash 에 플레이어 슬롯이 들어가 `kSimVersion` 이 3 이 되었다. 옛 리플레이는 버전이 다르다고 안내한다.
- 로드맵 Phase 3 의 시스템 분리가 앞당겨졌다. 2단계 틱(ADR-0008)은 아직이다.
- 두 갈래의 규칙이 그대로인지는 해시와 상태 비교로 확인했다. 방법과 결과는 `DEVELOPMENT_LOG.md` 에 있다.

## 대안

- **우리 갈래의 파일 분할을 유지하고 원격 기능만 옮기기**: 클래스가 여전히 하나라 시스템을 따로 시험할 수 없다.
- **둘 중 하나를 버리기**: 몇 주 분량의 검증된 작업을 다시 해야 한다.
- **리베이스**: 같은 충돌을 커밋마다 풀어야 하고, 이미 푸시한 이력을 고쳐 쓰게 된다.

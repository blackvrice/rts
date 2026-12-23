# RTS 개발 마스터 로드맵 상세 분할안

> **[2026-09-21 상태]** 이 문서는 **Vertical Slice 완성까지의 로드맵**입니다. 그 목표는 달성되었고,
> 프로젝트의 현재 상위 계획은 [`docs/ENGINE_ROADMAP.md`](docs/ENGINE_ROADMAP.md)(맵 주도 엔진 전환)로 이동했습니다.
> 아래 2.1 / 2.2 절은 각각 2026-06-12 / 2026-06-26 시점의 스냅샷이며 **이력으로 보존**합니다.
> 현재 유효한 우선순위는 1장과 2.3절을 보십시오. Phase 0~ 이하의 Epic/Feature 분할은 이미 구현된
> 기능의 설계 근거로 계속 참조 가치가 있으므로 그대로 둡니다.
>
> **2026-11-04 안내:** 현재 기준 개발 계획은 [`GAME_COMPLETION_ROADMAP.md`](GAME_COMPLETION_ROADMAP.md)(완성형 싱글플레이 RTS v1.0, 포트폴리오 마감 제외)이다.
> 이 문서는 Phase 0~8 구현 이력과 세부 근거로 유지한다.

> 본 문서는 `RTS_GAME_BLUEPRINT.md` 아키텍처를 기준으로 RTS 게임 개발 로드맵을 실제 개발 티켓 단위까지 세분화한 문서입니다.  
> 각 항목은 GitHub Issue, GitHub Project, Notion, Jira 등에 바로 옮길 수 있도록 **Epic → Feature → Task → 완료 기준** 형태로 구성합니다.

---

# 0. 문서 목적

본 문서의 목적은 다음과 같습니다.

```text
1. 현재 개발 상태를 명확히 정리한다.
2. 앞으로 구현할 기능을 작은 작업 단위로 분할한다.
3. 우선순위가 높은 Vertical Slice를 먼저 완성한다.
4. RTS 핵심 루프를 실제 런타임에서 동작하게 만든다.
5. 추후 AI, Fog of War, Save/Replay, Network 확장 기반을 마련한다.
```

---

# 1. 전체 우선순위

핵심 목표였던 **작은 RTS 한 판이 끝까지 플레이되는 Vertical Slice**는 달성되었습니다.
목표가 "포트폴리오용 슬라이스"에서 **"스팀 출시 가능한, 맵이 게임을 정의하는 RTS 엔진"**으로 바뀌었으므로
우선순위도 아래와 같이 재정렬합니다. (상세: [`docs/ENGINE_ROADMAP.md`](docs/ENGINE_ROADMAP.md))

```text
0. 안전망 구축 — 골든 worldHash + 결정론 회귀 하네스        ★ 리팩터링 착수의 선행 조건
1. 리팩터링 트랙 A — 죽은 코드 제거 -> 특성화 조사 -> 능력 질의 치환
                     -> Unit 컴포넌트 분해 -> TypeId 전환 -> enum 제거
2. .rtsmap 맵 패키지 + 지형 레이어 + 다중 플레이어 슬롯
3. 리팩터링 트랙 B — 규칙 계층 분해(GameLogicManager 105KB) + 인터페이스 분할
4. Lua 트리거 (결정론 계약 하에) + 승패 데이터화
5. 내장 맵 에디터
6. Steam / 워크샵 / 출시 폴리시
```

0번이 나머지 전부의 전제입니다. 리팩터링은 "동작을 바꾸지 않는 변경"이고,
그것을 증명하는 장치가 없으면 리팩터링이 아니라 재작성입니다.

기존 우선순위였던 잔여 UX·룰 항목(RallyPoint 월드 마커, InvalidCommand 피드백, 우클릭 resolver,
모든 건물 파괴 패배 fallback)은 **폐기가 아니라 흡수**되었습니다. 승패 정책은 5번에서 맵 데이터로,
UX 항목은 7번의 출시 폴리시로 이동합니다.

---

# 2. 상태 표기 기준

```text
[100%] : 기능이 실제 런타임 동작으로 연결되어 사용 가능
[1~99%] : 일부 모델, 명령, UI, 렌더링은 있으나 전체 로직이 연결되지 않음
[0%] : 아직 구현이 없거나 핵심 시스템에 연결되지 않음
~ : 핵심 기능은 동작하나 원래 요구의 세부 정책, 최적화, QA 또는 고도화가 남음
```

---

# 2.1 현재 소스 검증 요약 *(2026-06-12 스냅샷 · 이력)*

검증 기준: `2026-06-12` 현재 `include/`, `src/`, `data/`의 실제 소스와 작업트리 변경 포함.

```text
핵심 루프 완료:
- 선택/명령/이동/채집/건설/생산/전투/AI/승패
- Fog of War / Minimap / Command Card
- JSON/Tiled 맵 로딩
- Save / Load / Replay / WorldHash 핵심
- Phase 8 AI / sound / effect / optimization

주요 잔여:
- RallyPoint UI 표시
- 모든 건물 파괴 시 패배 fallback
- 건설 가능 지형 태그 / 아군 건물 근처 조건
- 일반 InvalidCommand 사운드/커서 이벤트
- Fixed 사거리/투사체 마이그레이션
- Local Avoidance EntityId 순서 결정론
- Save CommandQueue 저장, WorldHash 명령/생산 큐 포함
- Replay 재생 속도 조절
- 큰 맵 기준 FoW 캐싱/Dirty 추적, 밸런스/수동 QA
```

---

# 2.2 2026-06-26 소스 분석 기반 다음 개발 계획 *(이력 · 2.3으로 대체됨)*

검증 기준: `2026-06-26` 현재 작업트리의 `include/`, `src/`, `data/`, `docs/` 실제 소스.
현재 작업트리는 기존 미커밋 변경이 많은 상태이므로, 아래 계획은 "현재 파일 내용" 기준이며 커밋 경계 정리는 별도 선행 작업으로 본다.

실행 확인:

```text
- 빌드: C:\Program Files\JetBrains\CLion 2026.1.2\bin\cmake\win\x64\bin\cmake.exe --build cmake-build-debug --target RTS -- -j 4
  - 결과: ninja: no work to do
- 실행: cmake-build-debug\RTS.exe 5초 smoke run
  - 결과: 5초 동안 유지됨
```

## 핵심 진단

```text
완료로 볼 수 있는 것:
- 작은 RTS 한 판의 기본 루프는 이미 동작한다.
- 로비 -> 리플레이 목록 -> 게임 재생, 리플레이 중 입력 잠금, 종료 프레임 freeze가 구현되어 있다.
- HUD 명령 카드, 생산 리스트, 빌드 메뉴, 다중 선택 초상화, 데이터 기반 아이콘이 구현되어 있다.
- 건물 footprint 기반 충돌/패스파인딩, 유닛 겹침 분리, 타일 기반 sightRange가 구현되어 있다.

지금 부족한 것:
- 자동화 테스트/QA 하네스가 거의 없다. 현재 안정성은 대부분 빌드 + 짧은 실행 + 수동 확인에 의존한다.
- Save/Load는 스냅샷 범위가 얕다. 유닛 명령 큐, rally point, 건설 진행도, 생산 진행도, gather/build 타겟, AI 타이머, 투사체 상태가 완전 복원되지 않는다.
- Replay는 mapPath를 저장하지만 실제 시작 월드는 `tiled_skirmish.tmx` 경로에 강하게 묶여 있다. 리플레이 메타데이터와 재생 UX도 부족하다.
- WorldHash는 위치/HP/action/team 중심이라 생산 큐, 명령 큐, 투사체, rally, 진행도 같은 결정론 상태를 충분히 덮지 못한다.
- Fixed 기반 결정론은 이동 커널 일부에만 들어갔다. 공격 사거리, 추격, 투사체, 충돌 push, local avoidance는 여전히 float와 삽입 순서 tie-break에 기대고 있다.
- RallyPoint는 실제 로직은 있으나 월드 마커 UI가 없다. InvalidCommand, repair/build resolver, 미완성 아군 건물 우클릭 처리도 아직 정책/UX가 빈다.
- 맵/시나리오 파이프라인은 Tiled import가 가능하지만 시작 맵 선택, start marker 활용, 대형 맵 충돌 경계/성능 검증이 부족하다.
```

## 우선순위 개발 순서

### Sprint 0. 작업트리와 기준선 정리

```text
목표:
- 현재 staged/unstaged 변경을 기능 단위로 확인하고, 다음 개발이 섞이지 않게 기준선을 만든다.

작업:
- git status를 기준으로 현재 변경을 "리플레이/로비", "HUD/아이콘", "충돌/회피", "데이터 튜닝", "문서"로 분류한다.
- 각 묶음이 빌드/5초 smoke run을 통과하는지 확인한다.
- 기존 미커밋 작업을 사용자 의도에 맞게 커밋/푸시하거나, 최소한 다음 작업에서 건드리지 않을 파일 목록을 확정한다.

완료 기준:
- 다음 코드 작업이 기존 변경과 섞이지 않는다.
- DEVELOPMENT_LOG.md 또는 관련 문서에 기준선이 남아 있다.
```

### Sprint 1. 자동 QA 하네스 구축

```text
목표:
- "빌드는 되는데 플레이 중 깨짐"을 줄이기 위한 최소 자동 검증을 만든다.

작업:
- CTest 또는 별도 headless smoke executable을 추가한다.
- DataRegistry JSON 로드, Tiled map load, TechTreeValidator, Fixed math, Save/Load roundtrip, Replay hash 비교를 자동 검사한다.
- 현재 수동 QA 항목(선택/이동/채집/건설/생산/전투/승패/FoW/미니맵/리플레이)을 체크리스트 문서로 만든다.

완료 기준:
- `cmake --build ... --target RTS` 이후 자동 검증 명령 하나로 핵심 회귀를 잡을 수 있다.
- 실패 시 어느 시스템이 깨졌는지 로그가 남는다.
```

### Sprint 2. Save/Replay 정확도 보강

```text
목표:
- 저장/불러오기와 리플레이가 "보이는 상태"가 아니라 시뮬레이션 상태를 충분히 복원하도록 만든다.

작업:
- UnitOrder queue, 현재 action 세부 상태, gather/build target EntityId, carrying resource, rally point를 저장/복원한다.
- 건설 진행도와 생산 front-item 진행도를 저장/복원한다.
- ReplayLog의 mapPath를 실제 `setupInitialWorld` 입력으로 사용하고, 리플레이 파일에 result/duration/map metadata를 추가한다.
- Replay 재생 속도(일시정지, 1x/2x/4x 또는 tick step)를 UI/LogicThread 정책으로 설계한다.

완료 기준:
- Save -> Load 후 WorldHash가 의미 있게 유지되거나, 차이가 나는 필드가 명시적으로 설명된다.
- 다른 맵에서 기록한 리플레이가 해당 맵으로 재생된다.
```

### Sprint 3. 결정론/WorldHash 확장

```text
목표:
- 향후 lockstep 멀티플레이어를 염두에 두고 재현성과 divergence 검출 범위를 넓힌다.

작업:
- local avoidance와 formation tie-break를 world insertion order 대신 EntityId 정렬로 바꾼다.
- 공격 사거리/추격 판정, projectile 이동/도착 판정, collision push 일부를 Fixed 기반으로 점진 전환한다.
- WorldHash에 production queue, unit order queue, projectile state, rally point, build/train progress를 포함한다.
- hash checkpoint 실패 시 expected/actual뿐 아니라 의심 state 카테고리를 출력한다.

완료 기준:
- 같은 입력 로그에서 hash divergence가 더 촘촘하게 잡힌다.
- 겹침 분리와 대형 부대 이동이 반복 실행마다 같은 결과를 낸다.
```

### Sprint 4. RTS UX와 정책 마감

```text
목표:
- 이미 구현된 시스템을 플레이어가 읽고 조작하기 쉽게 만든다.

작업:
- RallyPoint 월드 마커와 선택 건물 HUD 표시를 추가한다.
- InvalidCommand 공통 피드백(사운드, 커서, 짧은 HUD hint)을 만든다.
- 우클릭 resolver를 보강한다: 미완성 아군 건물은 build/repair, 완성 아군 건물은 rally/repair 정책으로 분리한다.
- 모든 건물 파괴 패배 fallback을 TownHall 패배 조건과 함께 정책화한다.
- 건설 가능 지형 태그와 아군 건물 근처 건설 조건을 데이터/맵 레이어에서 지원할지 결정한다.

완료 기준:
- 플레이어가 실패 명령의 이유를 즉시 알 수 있다.
- 생산 건물 rally와 worker repair/build가 직관적으로 동작한다.
```

### Sprint 5. 콘텐츠/성능 Polish

```text
목표:
- 포트폴리오용 수직 슬라이스를 보기 좋고 안정적인 데모로 마감한다.

작업:
- 30초 데모 GIF/스크린샷을 README에 추가한다.
- synthesized tone을 실제 Tiny Swords 또는 별도 사운드 에셋으로 교체할지 결정한다.
- 큰 맵 기준 Fog of War dirty tracking/mask cache가 필요한지 프로파일링한다.
- 밸런스 QA: 초반 자원, AI wave 타이밍, 건물/유닛 체력, 생산 시간, 이동 속도를 한 판 흐름 기준으로 조정한다.
- map selector 또는 lobby scenario 선택을 추가한다.

완료 기준:
- 새 사용자가 README만 보고 빌드/실행/한 판 플레이를 재현할 수 있다.
- 데모 한 판이 지나치게 길거나 막히지 않고 승패까지 자연스럽게 이어진다.
```

## 가장 먼저 착수할 티켓 *(2026-09-21 결과)*

```text
1. 현재 미커밋 작업트리 정리와 기준선 커밋 여부 결정      -> 완료 (Sprint 0 Worktree Baseline)
2. CTest/headless smoke 검증 골격 추가                    -> 완료 (rts_headless_smoke)
3. Save/Load 스냅샷 확장: rally/progress/UnitOrder queue   -> 완료 (Sprint 2)
4. ReplayLog mapPath 실제 적용                            -> 완료 (Sprint 2)
5. RallyPoint 월드 마커 UI                                -> 미착수, 2.3의 Phase 6으로 이동
```

Sprint 0~3은 2026-06-26~28에 완료되었고 이후 포트폴리오 맵, 오디오 스레드, A* 틱 스톨 수정,
원형 Fog 리빌, 시야 기반 사운드 게이팅이 추가되었습니다. Sprint 4(UX·정책 마감)는 착수되지 않았으며
2.3의 Phase 6으로 흡수됩니다.

---

# 2.3 2026-09-21 엔진화 전환 계획 *(현재 유효)*

## 목표 재정의

```text
이전: 포트폴리오용 Vertical Slice 한 판이 끝까지 플레이된다.     -> 달성
현재: 스팀에 출시 가능한 RTS. 맵 파일이 게임을 정의하고,
      프로그램은 어떤 맵이 와도 동일하게 동작하는 엔진이 된다.

요구사항 1. Map 파일이 Resource / Trigger / TileMap / Unit Setting 등 기본 설정을 소유한다.
요구사항 2. 프로그램은 HUD / Command / 게임 로직만 소유하고, 맵 설정이 달라도 동일 동작한다.
            즉 맵 에디터가 이 게임을 게임 엔진으로 사용할 수 있어야 한다.

1차 출시 범위: 싱글 스커미시 + 내장 맵 에디터 + Steam 워크샵
              (캠페인 / 멀티플레이어는 1차 범위 밖. 단 설계는 둘 다 열어둔다.)
확정 사항:    맵 포맷 = 자체 .rtsmap 패키지 + 게임 내장 에디터
              트리거   = Lua 임베딩 (샌드박스 + 결정론 계약 필수)
```

## 전환을 막는 지점 (2026-09-21 소스 기준)

```text
B1. 타입이 C++ enum
    core/model/UnitType.hpp: enum class UnitType { Marine, Warrior, Archer, Worker }
    DataRegistry의 저장소가 전부 enum 키. 문자열 id는 enum으로 가는 별칭일 뿐.
    -> 맵/데이터가 새 유닛·건물을 추가할 수 없다. 가장 큰 단일 블로커.

B2. 맵 스키마가 2인 고정
    MapData: playerGold/playerWood/enemyGold/enemyWood
    GameLogicManager: m_lastResourceLog[3]
    -> 3인 이상, 팀 구성, 슬롯별 설정이 불가능.

B3. 지형 레이어가 없음
    MapData는 blockedTiles만 보유. TileMapSoA는 선언만 있고 로더가 채우지 않음.
    TileStaticData는 미정의 ResourceId를 참조하는 미사용 스텁.
    -> 맵이 지형 종류/이동비용/시야차단을 정의할 수 없다.

B4. 승패와 AI가 하드코딩
    checkVictoryDefeat(), findTownHall(), countTownHalls(),
    AiBuildOrderState{Opening, Gather, BuildBarracks, ProduceArmy, Attack, Rebuild}
    -> 맵마다 다른 목표가 불가능. AI가 barracks라는 특정 id를 코드로 안다.

B5. 규칙이 한 파일에 뭉쳐 있음
    src/game/game/GameLogicManager.cpp 105 KB (+ GameUIManager 54 KB, SfmlHudOverlay 59 KB)
    -> 트리거 훅을 끼울 경계가 없다. 이 상태로 Lua를 얹으면 더 굳는다.

B6. 모델이 상속 기반 God 객체
    IGameElement가 move/attack/gather/build/cast를 전부 선언
      -> Unit에 build(){} / cast(){} 빈 override, ResourceNode가 attack()을 강제 구현.
    Unit은 멤버 40여 개로 이동/전투/채집/건설/순찰 상태를 모두 보유.
      -> Warrior 인스턴스도 WorkerGatherState를 들고 다닌다.
    -> 능력이 타입에 고정되어 데이터가 유닛을 정의할 수 없다. B1과 같은 뿌리.

(참고) 이미 버려진 ECS 잔재가 남아 있어 혼선을 만든다. 리팩터링 첫 커밋에서 제거한다.
    core/ecs/Registry.hpp        미사용. unordered_map 기반이라 순회 순서가 비결정적.
    core/ecs/Entity.hpp          위와 한 쌍. 미사용.
    core/entity/UnitEntity.hpp   존재하지 않는 경로를 참조 -> 컴파일 불가. 빌드에서 빠져 있음.
    core/entity/BuildingEntity.hpp / TileInstance.hpp   동상.
  유지 대상은 core/ecs/EntityId.hpp 와 EntityManager.hpp 뿐. 이 둘은 실제로 쓰이고 잘 동작한다.
```

**B1 · B5 · B6이 임계 경로**입니다. 그리고 B1과 B6은 사실상 같은 작업의 양면입니다 —
`unitType() == UnitType::Worker`를 지우려면 그 자리를 "이 유닛이 채집 **능력**을 가졌는가"가
대신해야 하고, 그것이 곧 컴포넌트의 유무입니다. 따로 진행하면 `Unit.cpp`(45KB)와
`GameLogicManager.cpp`(105KB)를 두 번 훑게 되므로 **하나의 트랙으로 묶습니다.**

전면 ECS(SoA 컴포넌트 배열 + 쿼리)는 **채택하지 않습니다.** 캐시 이득은 엔티티 수천~수만
규모에서 의미가 있는데 현재는 수백이고, 실제 병목이던 A* 틱 스톨은 이미 해결되었습니다.
반면 비용은 worldHash·save/load·replay를 전부 재검증하는 것입니다. 컴포넌트 보유(조합)
구조까지만 가고, 필요해지면 그 위에서 확장합니다.

## Phase 구성

```text
Phase 0  기준선 + 안전망         문서 동기화(완료) + 골든 해시 + 결정론 회귀 하네스.
Phase 1  리팩터링 트랙 A (B1·B6)  타입과 모델. 아래 세부 단계 참조.
Phase 2  맵 패키지 + 지형 (B2·B3) .rtsmap 컨테이너, 다중 슬롯, terrain 레이어, 레거시 임포터.
Phase 3  리팩터링 트랙 B (B5)     규칙 계층 분해 + IGameElement 인터페이스 분할. Lua 이전 필수.
Phase 4  Lua 트리거 (B4 흡수)     샌드박스 + 결정론 계약 + ScenarioController.
Phase 5  내장 맵 에디터           지형 브러시, 엔티티 인스펙터, 슬롯/영역/스크립트 편집, 테스트 플레이.
Phase 6  Steam / 워크샵 / 폴리시   UGC 업로드, 구독 맵, 설정 화면, 잔여 UX 항목 흡수.
```

Phase 1과 3이 리팩터링, 2·4·5·6이 기능 추가입니다.
**리팩터링 구간에는 새 기능을 넣지 않습니다.** 회귀가 생겼을 때 원인이 리팩터링인지
신기능인지 구분할 수 없게 되고, 그 순간 worldHash 회귀 검사가 무용지물이 됩니다.

## Phase 0 — 안전망 (리팩터링 착수 전 필수)

```text
문서 (2026-09-21 완료):
- 본 절 신설, 1장 우선순위 재작성, 2.1/2.2를 이력으로 표기
- docs/ENGINE_ROADMAP.md · docs/MAP_FORMAT_SPEC.md 작성, README/ARCHITECTURE/SOURCE_STRUCTURE 링크

안전망 (남은 작업):
- 골든 해시 기록: portfolio 맵의 초기 / 30틱 / 90틱 worldHash를 저장소에 커밋
- rts_headless_smoke 확장:  --map <path> --ticks N --verify-hash <expected>
    · 같은 맵 + 같은 입력 2회 실행 -> 최종 해시 동일      (실행 간 재현성)
    · 임의 틱에서 Save -> Load -> 이후 N틱 해시 동일      (스냅샷 완전성)
    · 기록된 리플레이 재생 -> divergence 0건              (명령 스트림 재현성)
- 위 3종을 CTest 케이스로 등록. 한 명령으로 돌아가야 한다.

완료 기준:
- 리팩터링 커밋 하나를 만든 뒤 "동작이 같다"를 사람 눈이 아니라 명령 하나로 증명할 수 있다.
- 해시가 깨졌을 때 어느 틱에서 갈라졌는지 로그로 좁힐 수 있다.
```

이 하네스는 나중에 그대로 **워크샵 맵 검증 도구**가 됩니다. 맵 제작자가 자기 맵으로 같은 명령을
돌려 결정론 위반을 스스로 확인할 수 있게 되므로 투자 대비 회수가 두 번 일어납니다.

## Phase 1 — 리팩터링 트랙 A 세부 (B1 · B6)

```text
1.1 죽은 코드 제거              위험도 0. 빌드에 포함되지 않은 파일들.
1.2 특성화 조사                 코드 변경 없음. ★ 이 트랙의 설계 전부
      UnitType:: / BuildingType:: / ResourceType:: 출현을 전수 조사하고
      각 출현을 "이 코드가 실제로 알고 싶었던 것"으로 번역해 역할(role) 목록을 만든다.
        unitType() == Worker -> 채집 능력이 있는가
        type == TownHall     -> 자원 반납 지점인가 / 주요 건물인가
        type == Barracks     -> 이 팀의 병력 생산 건물인가 (AI 프로필이 지정)
      산출물: 역할 목록 = StaticData에 추가할 속성 목록 = 추출할 컴포넌트 목록
      (세 목록이 일치하지 않으면 경계가 잘못 그어진 것이다)
1.3 GameLogicManager 기계적 TU 분할     위험도 0. 클래스 구조 불변, 구현 파일만 분리.
      GameLogicManager.cpp -> _Combat / _Economy / _Production / _Construction
                              / _Orders / _Ai / _Replay .cpp
      동작이 바뀔 수 없고, Phase 3에서 시스템으로 승격할 경계가 미리 그어진다.
1.4 능력 질의 치환              enum은 그대로 두고 분기의 근거만 데이터로.
      before: if (unit.unitType() == UnitType::Worker)
      after : if (unit.staticData().canGather)
      역할 하나 = 커밋 하나. canGather -> isDropOff -> producesUnits -> ...
1.5 컴포넌트 추출 (B6)
      Unit = 셸(EntityId, team, position, hp, action, staticData 참조) +
        MovementComponent  path, gridPath, moveTarget, finalTargetWorld, moveSpeed
        CombatComponent    attackPhase, timer, targetId, weapon/armor, splash, domain
        GatherComponent    WorkerGatherState 그대로            (optional)
        BuildComponent     buildTargetId, buildTimeSeconds     (optional)
        OrderComponent     orderQueue, patrol / attackMove 상태
        VisionComponent    sightRange
      optional<T> 보유 -> 컴포넌트의 유무 = 능력의 유무.
      Unit::RuntimeState가 이미 이 묶음의 직렬화 뷰이므로 save/load는 오히려 단순해진다.
      추출 순서: Gather(상태만 이동, 연산 불변 -> 해시 검증 첫 시험대)
                 -> Combat -> Movement -> Order
1.6 TypeId 전환                 core/type/TypeId.hpp 도입 -> DataRegistry 재키잉
      -> 모델 멤버 교체 -> seedDefaults()를 data/rulesets/core/*.json으로 이관 -> enum 제거
      ★ worldHash에는 index()가 아니라 stableHash()(FNV-1a of id string)를 넣는다.
        인터닝 순서는 맵 로드 순서에 따라 달라지므로 index()를 넣으면 같은 상태가 다른 해시를 낸다.
1.7 데이터가 능력을 결정
      "worker": { "components": ["move","gather","build"], "moveSpeed": 90 }
      "archer": { "components": ["move","attack"], "range": 7, "projectile": "arrow" }
      -> 여기서 요구사항 1의 "Unit Setting"이 성립한다.

Phase 1 완료 기준:
- 새 유닛을 units.json에 추가하는 것만으로 게임에 등장한다 (재컴파일 없음).
- grep으로 UnitType:: / BuildingType:: 가 0건.
- Warrior 인스턴스가 채집 상태를 들고 다니지 않는다.
- 전 구간에서 90틱 worldHash가 Phase 0 골든값과 동일하다.

리스크:
- 1.4~1.6은 Unit.cpp(45KB)와 GameLogicManager.cpp(105KB) 전반을 건드린다.
  반드시 역할/컴포넌트 하나씩 끊어 커밋하고 커밋마다 해시를 돌린다.
- 컴포넌트로 옮기면서 필드 순서나 float 연산 순서가 바뀌면 해시가 달라진다.
  해시가 깨지면 "리팩터링이 동작을 바꿨다"는 신호이므로 그 커밋에서 해결하고 넘어간다.
```

각 Phase의 세부 작업·완료 기준·리스크는 [`docs/ENGINE_ROADMAP.md`](docs/ENGINE_ROADMAP.md),
`.rtsmap` 포맷의 규범 정의는 [`docs/MAP_FORMAT_SPEC.md`](docs/MAP_FORMAT_SPEC.md)에 있습니다.

## 전 Phase 공통 불변식

```text
1. rts_headless_smoke 통과
2. 같은 맵 + 같은 입력 -> 같은 최종 worldHash (2회 실행 비교)
3. Save -> Load -> 같은 틱 worldHash 동일
4. 리플레이 재생 중 hash divergence 0건
5. 시뮬레이션 경로에 새 부동소수 도입 금지 (신규 코드는 Fixed 또는 정수)
6. 리팩터링 커밋은 90틱 worldHash가 골든값과 동일해야 한다 (동작 불변의 증명)
7. 리팩터링 구간(Phase 1·3)에 신기능을 섞지 않는다
```

2~4번은 Phase 0의 하네스가 자동으로 검사합니다. 6번이 깨졌다는 것은 리팩터링이 동작을
바꿨다는 뜻이므로, 다음 커밋으로 넘어가지 않고 그 자리에서 원인을 찾습니다.

## 지금 착수할 티켓

```text
1. [Phase 0]   문서 동기화                                            -> 2026-09-21 완료
2. [Phase 0]   portfolio 맵의 초기/30틱/90틱 worldHash를 골든값으로 커밋
3. [Phase 0]   rts_headless_smoke에 --map / --ticks / --verify-hash 추가,
               2회 실행 비교 · Save/Load 해시 · 리플레이 divergence를 CTest 케이스로 등록
4. [Phase 1.1] 죽은 ECS 스텁 제거 (core/entity/*, core/ecs/Registry.hpp, core/ecs/Entity.hpp)
5. [Phase 1.2] UnitType:: · BuildingType:: 출현 전수 조사 -> 역할/컴포넌트 목록 도출
6. [Phase 1.3] GameLogicManager.cpp를 기능별 번역 단위로 기계 분할
7. [Phase 1.4] 첫 역할 치환: UnitType::Worker -> staticData().canGather
8. [Phase 1.5] 첫 컴포넌트 추출: GatherComponent
```

**3번까지가 안전망입니다. 4번 이후는 3번이 끝나기 전에 시작하지 않습니다.**
5번(특성화 조사)이 트랙 A 전체의 설계이므로 코드를 바꾸지 않는 단계에 시간을 충분히 씁니다.

---

# 3. Phase 0. Vertical Slice

## 목표

```text
일꾼이 자원을 캐고,
건물을 짓고,
병사를 생산하고,
적 기지를 공격해서,
승리/패배가 발생하는 최소 RTS 완성
```

---

## Epic 0.1 유닛 기본 제어

현재 상태: `[95% — 선택 우선순위·더블클릭·컨트롤그룹 구현 확인 / 맵 밖 비활성 선택 정리 정책만 후속]`

### 완료된 항목

```text
- 마우스 드래그 선택
- 단일 선택
- 우클릭 이동
- 선택 UI 동기화
- 기본 부대 지정
```

### 추가 점검 Task

```text
[x] 선택된 유닛 사망 시 선택 목록에서 자동 제거
[~] 선택 중인 유닛이 맵 밖/비활성 상태가 되면 선택 해제 (Dead/expired 선택 정리는 구현, 맵 밖 비활성 정책은 후속)
[x] 드래그 선택 시 건물/유닛 우선순위 적용 (플레이어 유닛 > 유닛 > 기타)
[x] 같은 타입 더블클릭 선택 준비 (Ctrl/더블클릭 selectSameType)
[x] Ctrl + 번호 부대 지정 안정성 테스트 (ControlGroupSystem + expired weak_ptr 정리)
```

### 완료 기준

```text
- 유닛 1기 선택 가능
- 유닛 다중 선택 가능
- 선택된 유닛만 명령을 받음
- 죽은 유닛은 더 이상 선택/명령 불가
```

---

## Epic 0.2 기본 전투

현재 상태: `[95% — 타겟 사망·공격 필터·명령 취소·충돌/렌더 제거 확인 / 시야 이탈 중단 정책은 후속]`

### 완료된 항목

```text
- 사거리 내 적 인지
- 적 추격
- 데미지 적용
- HP 감소
- 사망 처리
- 기본 공격 애니메이션 연동
```

### 추가 점검 Task

```text
[x] 공격 대상이 죽었을 때 다음 대상 탐색
[~] 공격 대상이 시야/사거리 밖으로 나갔을 때 추격/중단 처리 (사거리 밖 추격 구현, 시야 밖 중단 정책은 후속)
[x] 공격 불가능 대상 필터링 (Unit::canAttackTarget 중앙화)
[x] 아군 오인 공격 방지 (중립/아군 제외)
[x] 사망한 유닛의 충돌 제거 (Dead 요소 충돌 제외 + EntityId prune)
[x] 사망한 유닛의 렌더 오브젝트 제거 (ViewModel/선택/HUD가 Dead 요소 제외)
[x] 공격 중 Stop 명령 처리 (공격 FSM 취소)
[x] 공격 중 Move 명령 처리 (공격 FSM 취소)
```

### 완료 기준

```text
- 유닛 A가 유닛 B를 공격 가능
- HP가 0 이하가 되면 사망
- 사망한 유닛은 더 이상 타겟팅되지 않음
- 전투 중 이동/정지 명령이 정상 작동
```

---

## Epic 0.3 자원 채집 루프

현재 상태: `[95% — 엣지케이스(EntityId 핸들·MaxGatherers 재탐색·drop-off 재탐색) 완료 / 전용 디버그 로그만 후속]`

### 현재 구현된 항목

```text
- ResourceNode 모델 존재
- ResourceNode 렌더링 존재
- ResourceNode 자원량/채집량/채집 시간/예약 데이터 존재
- WorkerGatherState 기초 구현
- 자원 우클릭/GatherCommand 런타임 연결
- Worker Gather FSM 기초 구현
- Drop-off 탐색 및 PlayerResource 증가 연결
- 자동 반복 채집 기초 구현
```

### 남은 안정화 항목

```text
- (완료) EntityId 핸들 기반 gather 대상 참조 (targetResourceId/targetDropOffId, Epic 1.3)
- (완료) MaxGatherers 초과/예약 실패 시 다른 자원 재탐색 (handleGatherRedirects: NeedNewResource)
- (완료) Drop-off 건물 파괴 시 재탐색 (NeedNewDropOff → findClosestDropOffFor)
- 채집 루프 전용 테스트/디버그 로그 (후속)
```

---

### Feature 0.3.1 ResourceNode 데이터 확장

#### Task

```text
[x] ResourceType 추가
[x] ResourceAmount 추가
[x] GatherAmountPerTrip 추가
[x] GatherDurationTick 추가
[x] MaxGatherers 추가
[x] ReservedWorkers 목록 추가
[x] IsDepleted 상태 추가
```

#### 예시 구조

```cpp
struct ResourceNode
{
    EntityId id;
    ResourceType type;
    int amount;
    int gatherAmountPerTrip;
    int gatherDurationTick;
    int maxGatherers;
    std::vector<EntityId> reservedWorkers;
};
```

#### 완료 기준

```text
- 자원 노드가 남은 자원량을 가진다.
- 자원량이 0이 되면 고갈 상태가 된다.
- 고갈된 자원은 채집 대상이 될 수 없다.
```

---

### Feature 0.3.2 Worker 자원 운반 데이터 추가

#### Task

```text
[x] Worker가 현재 운반 중인 자원 타입 저장
[x] Worker가 현재 운반 중인 자원량 저장
[x] Worker의 최대 운반량 저장
[x] Worker가 채집 중인 ResourceNode 저장
[x] Worker가 돌아갈 Drop-off 건물 저장
```

#### 예시 구조

```cpp
struct WorkerGatherState
{
    ResourceType carryingType;
    int carryingAmount;
    int maxCarryAmount;

    EntityId targetResource;
    EntityId targetDropOff;

    int gatherProgressTick;
};
```

#### 완료 기준

```text
- Worker가 자원을 들고 있는지 알 수 있다.
- Worker가 어떤 자원을 채집 중인지 알 수 있다.
```

---

### Feature 0.3.3 GatherCommand 구현

#### Task

```text
[x] 자원 노드 우클릭 시 GatherCommand 생성
[x] 선택된 유닛 중 Worker만 필터링
[x] Worker가 아니면 명령 무시
[x] 고갈된 자원 노드면 명령 거부
[x] ResourceNode까지 이동 명령 연결
```

#### 완료 기준

```text
- Worker를 선택하고 자원을 우클릭하면 자원 쪽으로 이동한다.
- 전투 유닛은 GatherCommand를 받지 않는다.
```

---

### Feature 0.3.4 Worker Gather FSM 구현

#### 상태 흐름

```text
Idle
 ↓
MoveToResource
 ↓
ReserveGatherSlot
 ↓
Gathering
 ↓
CarryResource
 ↓
MoveToDropOff
 ↓
DropResource
 ↓
MoveToResource
```

#### Task

```text
[x] MoveToResource 상태 추가
[x] ReserveGatherSlot 상태 추가
[x] Gathering 상태 추가
[x] CarryResource 상태 추가
[x] MoveToDropOff 상태 추가
[x] DropResource 상태 추가
[x] 자동 반복 채집 처리
```

#### 완료 기준

```text
- Worker가 자원으로 이동한다.
- 일정 시간 채집한다.
- 자원을 들고 타운홀로 돌아간다.
- 타운홀 도착 시 PlayerResource가 증가한다.
- 다시 자원으로 이동한다.
```

---

### Feature 0.3.5 Drop-off 건물 탐색

#### Task

```text
[x] Drop-off 가능한 건물 타입 정의
[x] 완성된 아군 건물만 후보로 인정
[x] 가장 가까운 Drop-off 건물 탐색
[x] Drop-off 건물이 파괴되었을 때 재탐색
[x] Drop-off 건물이 없으면 Worker Idle 처리
```

#### 완료 기준

```text
- Worker가 가장 가까운 타운홀로 자원을 반납한다.
- 타운홀이 파괴되면 다른 Drop-off를 찾는다.
- Drop-off가 없으면 채집을 중단한다.
```

---

### Feature 0.3.6 자원 예약 시스템

#### Task

```text
[x] ResourceNode별 예약 Worker 목록 관리
[x] MaxGatherers 초과 시 다른 자원 탐색 또는 대기
[x] Worker 사망/명령 변경 시 예약 해제
[x] ResourceNode 고갈 시 예약 전체 해제
```

#### 완료 기준

```text
- 너무 많은 Worker가 하나의 자원 노드에 몰리지 않는다.
- 명령 취소 시 예약이 해제된다.
```

---

## Epic 0.4 유닛 생산 루프

현재 상태: `[95% — 생산/비용/스폰/RallyPoint 로직·사운드 완료(방향 우선·공간없으면 대기·적 rally면 AttackMove) / RallyPoint UI만 후속]`

### 현재 구현된 항목

```text
- Building 모델 존재
- HUD 연동 일부 존재
- 생산 큐 (Building train queue, 최대 5)
- 비용 차감 / 환불 (Cost + PlayerResourceState canAfford/pay/refund)
- 인구(food) 검사
- 생산 진행도 Tick 처리
- 유닛 스폰 위치 계산 (건물 주변 빈 타일 링 탐색)
- RallyPoint 설정(건물 우클릭) + 생산 완료 유닛 자동 이동
- T 핫키로 선택 건물 기본 유닛 생산
```

### 남은 항목

```text
- (완료) HUD 명령 카드에 생산 버튼 노출 (건물 선택 시 Train, Epic 6.4)
- 생산/취소 사운드 및 자원 부족 피드백
- RallyPoint UI 표시
- 런타임 건설 건물에 spawn 콜백 자동 연결
```

---

### Feature 0.4.1 생산 가능 건물 데이터 추가

#### Task

```text
[x] BuildingStaticData에 생산 가능 유닛 목록 추가 (produces, Epic 1.2)
[x] ProductionQueueSize 추가 (Building::kMaxTrainQueue = 5)
[~] RallyPoint 기본값 추가 (런타임 설정 지원 / 정적 기본값은 미사용)
[x] 생산 시간 데이터 연결 (UnitStaticData.buildTimeSeconds → Building::currentTrainTime)
```

#### 예시 구조

```cpp
struct BuildingStaticData
{
    BuildingTypeId id;
    std::vector<UnitTypeId> producibleUnits;
    int maxQueueSize;
};
```

#### 완료 기준

```text
- 특정 건물이 어떤 유닛을 생산할 수 있는지 데이터로 알 수 있다.
```

---

### Feature 0.4.2 ProductionQueue 구현

#### Task

```text
[x] ProductionQueueComponent 추가 (Building 내장 m_trainQueue로 구현)
[x] ProductionItem 구조 추가 (UnitType deque + 단일 진행 타이머로 단순화)
[x] Queue 삽입 함수 추가 (Building::trainUnit)
[x] Queue 취소 함수 추가 (Building::cancelLastTrain)
[x] 현재 생산 중인 항목 진행도 증가 (Building::tick m_trainTimer)
[x] 생산 완료 이벤트 발생 (spawnFn 콜백 호출)
```

#### 예시 구조

```cpp
struct ProductionItem
{
    UnitTypeId unitType;
    int progressTick;
    int requiredTick;
};

struct ProductionQueue
{
    std::deque<ProductionItem> items;
    int maxQueueSize;
};
```

#### 완료 기준

```text
- 건물에 생산 명령을 넣으면 큐에 쌓인다.
- 시간이 지나면 생산이 완료된다.
```

---

### Feature 0.4.3 생산 비용 처리

#### Task

```text
[x] UnitStaticData에 Gold/Wood/Supply 비용 추가 (goldCost/woodCost/foodCost + cost())
[x] 생산 시작 전 자원 검사 (canAfford)
[x] 자원 부족 시 생산 거부
[x] 생산 큐 추가 시 비용 즉시 차감 (pay)
[x] 생산 취소 시 환불 (refund)
[x] 인구수 부족 시 생산 거부 (canAfford가 foodUsed+cost <= foodCapacity 검사)
```

#### 완료 기준

```text
- 자원이 부족하면 유닛 생산이 되지 않는다.
- 생산 시 자원이 차감된다.
- 취소 시 자원이 환불된다.
```

---

### Feature 0.4.4 유닛 스폰 위치 계산

#### Task

```text
[x] 건물 footprint 주변 타일 검색 (findFreeSpawnPosition 링 탐색)
[x] 이동 가능한 타일 필터링 (isTileBlocked/isCellOccupied)
[x] RallyPoint 방향 우선 배치 (링 내 rally 최근접 빈 타일 선택)
[x] 스폰 위치가 없으면 생산 완료 대기 (findFreeSpawnPosition nullopt → m_pendingSpawns 재큐)
[x] 스폰 후 충돌 등록 (addElement → onCollisionChanged)
```

#### 완료 기준

```text
- 생산 완료된 유닛이 건물 주변 빈 공간에 생성된다.
- 건물 내부나 막힌 타일에는 생성되지 않는다.
```

---

### Feature 0.4.5 RallyPoint

#### Task

```text
[x] 건물 선택 후 우클릭으로 RallyPoint 설정
[ ] RallyPoint UI 표시
[x] 생산 완료 유닛에게 MoveCommand 자동 발행 (flushPendingSpawns에서 moveTo)
[x] RallyPoint가 적이면 AttackMove 처리 (isEnemyNear → issueAttackMove)
```

#### 완료 기준

```text
- 생산된 유닛이 RallyPoint로 자동 이동한다.
```

---

## Epic 0.5 건설 루프

현재 상태: `[95% — Build Preview·건설 진행도 UI·footprint walkability·건물 타입 선택 UI 확인 / 지형 태그·아군 근처 조건은 정책 후속]`

### 현재 구현된 항목

```text
- BuildCommand (buildingTypeId + position)
- BuildingStaticData (footprint/cost/buildTime/maxHp)
- 배치 가능 여부 검사 (canPlaceBuilding: footprint walkable·비점유)
- 자원 차감 (canAfford/pay)
- ConstructionSite (Building beginConstruction/advanceConstruction)
- Worker 건설 FSM (buildAt → updateBuild)
- 완성 건물 전환 (advanceConstruction 완료 시 production/drop-off 활성화)
- B 핫키 → 우클릭 배치 (Barracks 고정)
```

### 남은 항목

```text
- (완료) 건물 배치 프리뷰 (초록/빨강 footprint 고스트 — 0.5.2)
- (완료) 건설 중 진행도 UI (BuildingViewModel 청록 진행도 바)
- footprint를 그리드 walkability에 반영 (Epic 5.3, 현재 단일 점유 셀 기준)
- 건물 타입 선택 UI (Worker Build submenu에서 건물 타입 선택)
```

---

### Feature 0.5.1 BuildCommand 세분화

#### Task

```text
[x] BuildCommand에 BuildingTypeId 포함
[x] BuildCommand에 targetTile 포함 (position → 커서 타일 변환)
[x] Worker만 BuildCommand 가능하게 제한 (firstSelectedWorker)
[x] 건설 비용 검사 (canAfford)
[x] 건설 위치 검사 (canPlaceBuilding)
```

#### 완료 기준

```text
- Worker에게 특정 위치에 특정 건물을 짓는 명령을 내릴 수 있다.
```

---

### Feature 0.5.2 Build Preview

#### Task

```text
[x] 건설 버튼 클릭 시 프리뷰 모드 진입 (B → Build 모드, render()가 프리뷰 emit)
[x] 마우스 위치를 Grid 좌표로 변환 (worldToGrid + footprint origin)
[x] 배치 가능하면 초록색 표시 (canPlaceBuilding 미러)
[x] 배치 불가능하면 빨간색 표시
[x] ESC로 취소 (우클릭은 배치 — 기존 인터랙션 유지)
```

#### 완료 기준

```text
- 건설 전 배치 위치를 시각적으로 확인할 수 있다. ✅
```

---

### Feature 0.5.3 PlacementValidator

#### Task

```text
[x] 맵 경계 밖인지 검사 (isTileBlocked가 경계 포함)
[x] 타일이 이동 가능한지 검사 (isTileBlocked moveCost)
[x] 다른 건물 footprint와 겹치는지 검사 (isCellOccupied가 구조물 footprint 캐시 그리드 사용)
[x] 자원 노드와 겹치는지 검사 (isCellOccupied)
[x] 유닛과 겹치는지 검사 (isCellOccupied)
[~] 지형 타입이 건설 가능한지 검사 (별도 지형 태그 없이 walkability로 근사)
[ ] 필요한 경우 아군 건물 근처인지 검사
```

#### 완료 기준

```text
- 잘못된 위치에는 건물을 지을 수 없다.
```

---

### Feature 0.5.4 ConstructionSite 생성

#### Task

```text
[x] 건설 명령 승인 시 자원 차감 (pay)
[x] ConstructionSite 엔티티 생성 (beginConstruction한 Building)
[x] 임시 건물 렌더링 (건설 중 청록 진행도 바 + HP 램프 시각화)
[x] HP를 낮은 상태로 시작 (startHp = maxHp * 0.1)
[x] 진행도 progressTick 관리 (m_buildProgress)
```

#### 예시 구조

```cpp
struct ConstructionComponent
{
    BuildingTypeId buildingType;
    int progressTick;
    int requiredTick;
    std::vector<EntityId> builders;
};
```

#### 완료 기준

```text
- 건설 시작 시 미완성 건물이 맵에 생성된다.
```

---

### Feature 0.5.5 Worker Build FSM

#### 상태 흐름

```text
MoveToBuildSite
 ↓
Building
 ↓
Completed
 ↓
Idle
```

#### Task

```text
[x] Worker가 건설 위치로 이동 (updateBuild moveToward)
[x] 건설 가능 거리 도달 시 작업 시작 (kBuildInteractRange)
[x] 매 Tick 건설 진행도 증가 (advanceConstruction)
[x] Worker가 멀어지면 진행 정지 (범위 밖이면 진행 호출 안 함)
[x] 건설 완료 시 Building completed 처리
```

#### 완료 기준

```text
- Worker가 실제로 건물을 완성시킬 수 있다.
```

---

### Feature 0.5.6 건물 완성 처리

#### Task

```text
[x] ConstructionComponent 제거 (m_completed=true 전환으로 대체)
[x] Building.completed = true 처리
[x] 완성된 건물 HP 설정 (m_hp = m_maxHp)
[x] 생산 가능 건물이면 ProductionQueue 활성화 (완성 후 tick에서 train 가능)
[x] Drop-off 건물이면 자원 반납 후보 등록 (isDropOff = 완성 + TownHall)
[x] 타일 walkability 최종 반영 (Epic 5.3 구조물 footprint 점유 캐시 적용)
```

#### 완료 기준

```text
- 미완성 건물이 완성 건물로 전환된다.
- 완성 후 생산/반납/테크 기능이 작동한다.
```

---

## Epic 0.6 단순 적 AI

현재 상태: `[100% — 경제 루프·유료 생산·병력 웨이브·Phase 8 병영 재건설까지 구현 확인]`

### 목표

복잡한 AI가 아니라, Vertical Slice에서 게임이 끝날 수 있도록 하는 최소 AI를 구현합니다.

---

### Feature 0.6.1 AI PlayerState 생성

#### Task

```text
[x] AI 플레이어 리소스 생성 (PlayerId::Enemy 자원)
[x] AI 소유 건물 생성 (enemy TownHall/Barracks)
[x] AI 소유 유닛 생성 (enemy units + Barracks 생산)
[x] AI 업데이트 루프 추가 (GameLogicManager::updateAI)
```

#### 완료 기준

```text
- AI가 별도 PlayerId를 가진다.
```

---

### Feature 0.6.2 Wave Attack AI

#### Task

```text
[x] 일정 시간마다 공격 웨이브 생성 (kAiWaveInterval 35s)
[x] AI 전투 유닛 목록 수집 (Idle 적 전투 유닛)
[x] 플레이어 타운홀 위치 탐색 (findTownHall)
[x] AttackMove 명령 발행 (AttackMoveCommand 런타임 연결)
[x] 웨이브 쿨다운 적용 (m_aiWaveTimer)
```

#### 초기 구현 추천

```text
게임 시작 60초 후
AI 병사 5기 생성
플레이어 타운홀로 AttackMove
이후 90초마다 반복
```

#### 완료 기준

```text
- AI가 일정 시간 후 플레이어 기지로 공격해온다.
```

---

### Feature 0.6.3 AI 생산 루프

후순위 작업입니다.

#### Task

```text
[x] AI 일꾼 생산 (enemy TownHall이 워커를 cap(6)까지 유료 train)
[x] AI 자원 채집 (유휴 enemy 워커를 최근접 가용 자원으로 gather 배정)
[x] AI 병영 건설 (tryStartAiBarracks: 자원/선행조건/배치 검증 후 워커 건설)
[x] AI 병사 생산 (Barracks Warrior 주기적 유료 train — 비용 차감, 더 이상 무료 아님)
[x] 일정 수 이상 모이면 공격 (유휴 병사 ≥ kAiWaveArmySize 또는 타임아웃 시 웨이브)
```

Vertical Slice 단계에서는 Wave Attack AI만 먼저 구현해도 충분합니다.

---

## Epic 0.7 승패 조건

현재 상태: `[95% — 승/패 판정·배너·입력잠금·결과화면 재시작 완료 / "모든 건물 파괴" 대체 패배조건만 후속]`

---

### Feature 0.7.1 주요 건물 등록

#### Task

```text
[x] TownHall 타입 정의 (BuildingType::TownHall)
[x] Player별 주요 건물 목록 관리 (countTownHalls 집계로 대체)
[x] 건물 사망 이벤트 감지 (매 tick getAction==Dead 폴링)
```

---

### Feature 0.7.2 패배 조건

#### Task

```text
[x] 플레이어의 모든 TownHall 파괴 시 패배
[ ] 또는 모든 건물 파괴 시 패배 (TownHall 기준만 사용)
[x] 패배 UI 표시 (DEFEAT 배너)
[x] 입력 잠금 (inputLocked)
```

---

### Feature 0.7.3 승리 조건

#### Task

```text
[x] 모든 적 주요 건물 파괴 시 승리 (적 TownHall 0)
[x] 승리 UI 표시 (VICTORY 배너)
[x] 결과 화면 + 재시작 (배너 + "Press Enter to restart" → RestartCommand로 매치 리셋. 전용 씬 전환은 선택)
```

### 완료 기준

```text
- 적 타운홀을 파괴하면 승리한다.
- 내 타운홀이 파괴되면 패배한다.
```

---

# 4. Phase 1. Foundation

## 목표

```text
결정론적 시뮬레이션과 데이터 주도 설계 기반을 다진다.
```

---

## Epic 1.1 명령 버스 체계

현재 상태: `[90% — Logic/UI 버스 분리·UI World 직접 수정 방지·처리 순서 고정 확인 / 상시 Tick별 명령 로그는 후속]`

### 추가 점검 Task

```text
[x] LogicCommandBus와 UICommandBus 책임 분리 문서화 (SOURCE_STRUCTURE/DI 구성 확인)
[x] UI 명령이 직접 World를 수정하지 않도록 검증 (UI는 LogicCommand/UICommand 발행, World 변경은 LogicManager)
[x] Command 처리 순서 고정 (LogicThread가 command drain 후 fixed tick 실행)
[~] Tick별 명령 처리 로그 추가 (Replay recording 경로는 구현, 상시 디버그 로그는 후속)
```

### 완료 기준

```text
- UI는 명령만 발행한다.
- Simulation은 정해진 Tick에서 명령을 처리한다.
```

---

## Epic 1.2 데이터 주도 설계 확장

현재 상태: `[100% 완료]`

---

### Feature 1.2.1 UnitStaticData 확장

#### Task

```text
[x] maxHp
[x] attackDamage
[x] armor
[x] moveSpeed
[x] attackRange
[x] attackCooldown
[x] sightRange (Unit/Building JSON 값 저장·getter, Fog revealCircle 소비 연결)
[x] collisionRadius (CollisionSystem이 유닛별 반경 사용)
[x] costGold
[x] costWood
[x] supplyCost
[x] buildTime (buildTimeSeconds — 생산 시 건물이 유닛별 값 사용)
[x] weaponType (enum, JSON 문자열 매핑 + damageMultiplier 적용)
[x] armorType (enum, JSON 문자열 매핑 + Unit/Building 장갑 타입 적용)
```

---

### Feature 1.2.2 BuildingStaticData 추가

#### Task

```text
[x] maxHp
[x] footprintWidth
[x] footprintHeight
[x] costGold
[x] costWood
[x] buildTime (buildTimeSeconds)
[x] produces (데이터 목록, defaultUnitFor가 produces.front() 사용)
[x] providesSupply (완성 건물 합산으로 팀 foodCapacity 산정)
[x] isDropOff (BuildingStaticData 필드, Building::isDropOff가 데이터 참조)
[x] requirements (건설 시 선행 건물 완성 여부 검사)
```

---

### Feature 1.2.3 ResourceStaticData 추가

#### Task

```text
[x] resourceType
[x] initialAmount
[x] gatherAmountPerTrip
[x] gatherDurationTick (gatherDurationSeconds로 구현 — ResourceNode 런타임 단위와 정렬)
[x] maxGatherers
```

---

### Feature 1.2.4 DataRegistry 도입

#### Task

```text
[x] UnitTypeId 관리
[x] BuildingTypeId 관리
[x] ResourceTypeId 관리
[x] 문자열 ID → 내부 ID 변환 (unitById/buildingById/resourceById)
[x] 데이터 로드 실패 처리 (파일 누락·파싱 오류 시 빌트인 기본값 유지 + 로그)
[x] 데이터 검증 로그 출력 (미지 ID·범위 위반 경고, 로드 요약 출력)
```

#### 완료 기준

```text
- 유닛/건물/자원 데이터가 코드 수정 없이 변경 가능하다. ✅
  data/units.json·buildings.json·resources.json 편집 → 재실행만으로 반영.
```

---

## Epic 1.3 EntityId 시스템

현재 상태: `[100% 완료]`

---

### Feature 1.3.1 EntityId 타입 추가

#### Task

```text
[x] EntityId 구조체 추가 (core/ecs/EntityId.hpp)
[x] InvalidEntityId 정의 ({0xFFFFFFFF,0} 센티넬)
[x] index/generation 구조 결정 (uint32 index + uint32 generation)
[x] 비교 연산자 추가 (operator== = default)
[x] Hash 함수 추가 (std::hash<EntityId> 특수화)
```

#### 예시 구조

```cpp
struct EntityId
{
    uint32 index;
    uint32 generation;
};
```

---

### Feature 1.3.2 EntityManager 추가

#### Task

```text
[x] CreateEntity (core/ecs/EntityManager.hpp)
[x] DestroyEntity
[x] IsAlive
[x] GetGeneration
[x] Reuse index with generation increment (free list + generation bump on destroy)
```

---

### Feature 1.3.3 기존 IGameElement와 연결

#### Task

```text
[x] IGameElement에 EntityId 부여 (GameWorld::addElement가 부여, entityId()/setEntityId())
[x] 기존 포인터 참조를 EntityId 참조로 점진 교체 (attack target·gather 자원/드롭오프·build 대상 모두 핸들화)
[x] Target 포인터를 TargetEntityId로 변경 (Unit m_attackTarget/targetResource/targetDropOff/buildTarget → EntityId + resolver)
[x] Command 대상도 EntityId 사용 (AttackCommand가 대상 EntityId를 싣고, 로직이 검증 후 우선 사용·위치 폴백)
```

#### 완료 기준

```text
- 죽은 유닛을 참조해도 IsAlive로 검증 가능하다. ✅ (GameWorld::isAlive(EntityId) + pruneDeadEntities)
- 명령과 타겟팅이 EntityId 기반으로 동작한다. ✅ (런타임 타겟팅 전부 EntityId; AttackCommand가 대상 EntityId 전달)
```

---

## Epic 1.4 고정 틱 / 결정론

현재 상태: `[~82% — 1.4.1/1.4.2 완료, Fixed 토대+이동 무버 커널 전환 시작 / position 저장·충돌·사거리·투사체 Fixed 마이그레이션 후속]`

---

### Feature 1.4.1 Fixed Tick 정리

#### Task

```text
[x] Logic Tick Rate 상수화 (core/sim/SimClock.hpp: kLogicTickHz/kFixedDeltaSeconds/kLogicTickInterval)
[x] Render Delta와 Logic Delta 분리 (Logic=고정 dt via SimClock, Render=GameApp 루프 별도)
[x] Tick 번호 currentTick 관리 (GameWorld::currentTick()/advanceTick(), 매 tick 증가)
[x] 모든 Simulation Update가 Tick 기반으로 동작하는지 점검 (감사: sim 경로에 wall-clock/RNG 없음, 전부 고정 dt)
```

---

### Feature 1.4.2 Float 사용 구역 분리

#### Task

```text
[x] Simulation에서 float 사용 위치 조사 (Vector2D 위치/속도, moveSpeed, attackRange, 쿨다운/빌드/훈련 타이머, std::sqrt)
[x] Rendering 전용 float와 Simulation float 구분 (Render: animationSeconds·카메라 / Sim: 위 항목)
[x] 위치/속도/거리 계산 타입 통일 (현재 전부 float Vector2D로 통일 / Fixed 전환은 1.4.3)
```

---

### Feature 1.4.3 FixedPoint 도입 준비

처음부터 전체를 교체하지 말고 단계적으로 적용합니다.

#### Task

```text
[x] Fixed 타입 추가 (core/sim/Fixed.hpp — 16.16 고정소수, 컴파일타임 static_assert 검증)
[x] FixedVec2 추가
[x] Grid 좌표와 World 좌표 변환 함수 추가 (worldToGrid/gridToWorldCenter)
[~] 이동 계산부터 Fixed 적용 (라이브 경로추종 updateMove를 Fixed stepToward 커널로 전환 / position 저장·충돌 push·attack chase·moveToward는 후속 증분)
[ ] 공격 사거리 계산에 Fixed 적용 (후속)
[ ] 투사체 계산에 Fixed 적용 (후속)
```

#### 완료 기준

```text
- 같은 입력을 두 번 실행했을 때 결과가 동일하다. (미충족 — float 수학 잔존. 틱/입력 경로는 결정적이며, Fixed 마이그레이션 완료 시 달성)
```

---

# 5. Phase 2. Input / Command

## 목표

```text
플레이어의 조작을 유닛의 명령 큐로 변환하는 시스템을 완성한다.
```

---

## Epic 2.1 마우스 선택

현재 상태: `[100%]`

### 추가 Task

```text
[x] 선택 우선순위 적용 (플레이어 유닛 > 임의 유닛 > 건물/자원)
[x] 드래그 시 유닛 우선 / 건물 후순위 (혼합 드래그 시 유닛만 선택)
[x] Shift 선택 추가/제거 (드래그=추가, 클릭=토글)
[x] Ctrl 클릭 동일 타입 선택 (selectSameType)
[x] 더블클릭 동일 타입 선택 (350ms·16px 내 재클릭)
[x] 선택 가능 최대 개수 제한 (kMaxSelection=24)
[x] (보너스) 클릭 선택 픽박스 — degenerate Rect 클릭이 커서 아래 요소를 잡도록 수정
```

---

## Epic 2.2 기본 명령

현재 상태: `[90% — Move/Attack/Stop 검증·선택 필터링·주요 피드백 사운드 확인 / 일반 InvalidCommand 커서 이벤트는 후속]`

### 추가 Task

```text
[x] MoveCommand validation (입력 잠금, Dead 제외, 이동 가능 유닛만 MovementSystem 처리)
[x] AttackTargetCommand validation (EntityId/live/opposing-team/resource 검증 후 fallback)
[x] StopCommand validation (Dead 제외, queue/path 취소)
[~] 명령 실패 사운드/커서 이벤트 (자원 부족/명령 피드백 사운드 구현, 일반 InvalidCommand 커서 이벤트는 후속)
[x] 선택 유닛 중 명령 수행 가능 유닛만 필터링 (worker/building/combat 명령 경로별 필터)
```

---

## Epic 2.3 Smart Command Resolver

현재 상태: `[70% — 땅/적/자원 우클릭은 구현, repair/build/invalid 세부 resolver는 후속]`

### Task

```text
[x] 우클릭 대상이 땅이면 MoveCommand
[x] 우클릭 대상이 적이면 AttackTargetCommand
[x] 우클릭 대상이 자원이면 GatherCommand (handleAttackCommand의 resource 분기)
[ ] 우클릭 대상이 미완성 건물이면 Build/RepairCommand
[~] 우클릭 대상이 아군 건물이면 RallyPoint 또는 Repair (건물 선택 후 Move로 RallyPoint 설정은 구현, 유닛 우클릭 Repair/Rally resolver는 후속)
[ ] 우클릭 불가 대상이면 InvalidCommand
```

### 완료 기준

```text
- 플레이어는 대부분 우클릭만으로 상황에 맞는 명령을 내릴 수 있다.
```

---

## Epic 2.4 Command Queue

현재 상태: `[100% 완료]` (Move/Attack/Gather 혼합 체인)

---

### Feature 2.4.1 UnitOrder 구조 추가

#### Task

```text
[x] UnitOrder 타입 정의
[x] OrderType 정의
[x] TargetEntityId 추가 (ecs::EntityId — Attack/Gather 큐 대상이 generation 핸들로 해석)
[x] TargetPosition 추가
[x] AbilityId 추가
[x] BuildingTypeId 추가
```

---

### Feature 2.4.2 Queue 동작

#### Task

```text
[x] 일반 명령 시 기존 Queue Clear (Move/Attack/Gather/Build/AttackMove/Patrol)
[x] Shift 명령 시 Queue 뒤에 추가 (Move waypoint + 우클릭 스마트 Attack/Gather)
[x] 현재 명령 완료 시 다음 명령 Pop (issueNextQueuedOrder가 Move/AttackMove/Patrol/Attack/Gather 디스패치)
[x] Stop 시 Queue Clear
[x] Hold 시 Queue Clear 후 Hold 상태
[x] 큐가 있으면 자동 retarget보다 큐 우선 (대상 사망 시 다음 명령으로 진행)
```

#### 완료 기준

```text
- Shift 우클릭으로 여러 이동 지점을 예약할 수 있다. ✅
- 이동/공격/채집을 섞어 체인 예약할 수 있다(우클릭 스마트 명령). ✅
  Attack/Gather 큐 대상은 EntityId로 해석되어, 죽거나 재사용된 대상은 건너뛰고 큐가 진행된다.
```

---

## Epic 2.5 고급 명령

현재 상태: `[100% 기초]`

---

### Feature 2.5.1 AttackMove

#### Task

```text
[x] AttackMoveCommand 추가
[x] 목적지로 이동
[x] 이동 중 적 발견 시 공격
[x] 적 사망 후 원래 목적지로 복귀
[x] 목적지 도착 시 Idle 또는 Guard 상태
```

---

### Feature 2.5.2 Patrol

#### Task

```text
[x] PatrolCommand 추가
[x] A 지점과 B 지점 저장
[x] A↔B 왕복 이동
[x] 이동 중 적 발견 시 공격
[x] 적 사망 후 순찰 복귀
```

---

### Feature 2.5.3 Hold

#### Task

```text
[x] HoldCommand 추가 (기존 HoldPositionCommand 런타임 동작 연결)
[x] 위치 고정
[x] 사거리 내 적만 공격
[x] 사거리 밖 적 추격 금지
```

---

# 6. Phase 3. Movement

## 목표

```text
다수의 유닛이 충돌 없이 자연스럽게 목적지에 도달하도록 한다.
```

---

## Epic 3.1 A* 길찾기

현재 상태: `[100%]`

### 추가 점검 Task

```text
[x] 대각선 이동 가능 여부 정책 확정
[x] Corner cutting 방지
[x] 이동 불가 타일 처리
[x] 지형 비용 처리
[x] Path 실패 처리
```

---

## Epic 3.2 PathRequestQueue

현재 상태: `[80%]` (기본 큐 구현 완료, 100기 스트레스 수동 검증 필요)

### Task

```text
[x] PathRequest 구조 추가
[x] 요청 Queue 추가
[x] 한 Tick당 처리량 제한
[x] 요청 완료 콜백 또는 결과 저장
[x] 오래된 요청 취소
```

### 완료 기준

```text
- 유닛 100기가 동시에 이동해도 한 프레임이 급격히 멈추지 않는다.
```

---

## Epic 3.3 기본 충돌/정지

현재 상태: `[100%]`

### 추가 Task

```text
[x] 목적지 주변 빈 위치 찾기
[x] 충돌 반경 기반 겹침 방지
[x] 사망 유닛 충돌 제거
[x] 건물 충돌 반영
[x] ResourceNode 충돌 정책 결정
```

---

## Epic 3.4 Local Avoidance

현재 상태: `[80%]` (EntityId 기반 결정 순서 전환 필요)

### Task

```text
[x] 주변 유닛 검색
[x] 충돌 예상 검사
[x] Push Vector 계산
[ ] EntityId 순서로 결정론적 처리 (현재 World 삽입 순서 fallback)
[x] 이동 중 부드러운 회피 적용
[x] 지나치게 밀리는 현상 제한
```

### 초기 구현 추천

```text
RVO보다 먼저:
- 가까운 유닛끼리 살짝 밀어내기
- 목적지에 가까우면 정지 우선
- 막혔으면 재경로 요청
```

---

## Epic 3.5 Formation

현재 상태: `[100%]` (기본 grid-slot 분산 이동 구현 완료)

### Task

```text
[x] 선택 유닛 정렬
[x] 목적지 기준 Grid Slot 생성
[x] 각 유닛에 슬롯 할당
[x] 슬롯 위치가 막혔으면 근처 위치 검색
[x] 유닛별 MoveCommand 발행
```

### 완료 기준

```text
- 10기 이상 이동해도 한 점에 뭉치지 않는다.
```

---

# 7. Phase 4. Combat

## 목표

```text
상성과 세밀한 마이크로 컨트롤이 가능한 전투 엔진을 구축한다.
```

---

## Epic 4.1 기본 전투

현재 상태: `[100%]`

### 추가 안정화 Task

```text
[x] 타겟 사망 시 재탐색
[x] 공격 불가 대상 필터링 (Unit::canAttackTarget 중앙화 — 죽은/아군/중립 자원 제외, attack/beginAttack/holdEngage·자동획득 공통 적용)
[x] 공중/지상 공격 가능 여부 추가 준비 (MovementDomain + attacksGround/attacksAir 데이터·JSON 배선, canAttackTarget에서 레이어 검사)
[x] 사거리 계산 최적화 (m_attackRangeSq 캐시; 모든 사거리 비교는 distanceSq vs rangeSq 제곱 비교)
```

---

## Epic 4.2 무기/장갑 상성

현재 상태: `[100% 완료]`

### Task

```text
[x] WeaponType enum 추가 (core/data/CombatTypes.hpp)
[x] ArmorType enum 추가
[x] 상성 테이블 추가 (damageMultiplier(WeaponType, ArmorType))
[x] UnitStaticData에 armorType 연결 (Unit::armorType() override)
[x] WeaponData에 weaponType 연결 (Unit m_weaponType, 건물은 BuildingStaticData.armorType=Fortified)
[x] 데미지 공식에 배율 적용 (Unit 공격 시 attackDamage * damageMultiplier(weapon, target->armorType()))
```

### 완료 기준

```text
- 관통 무기는 경장갑에 강하다.
- 공성 무기는 건물에 강하다.
```

---

## Epic 4.3 공격 FSM 분리

현재 상태: `[100% 완료]`

### Task

```text
[x] AttackState enum 추가 (Unit::AttackPhase)
[x] Ready 상태
[x] PreCast 상태 (선딜 = attackCooldown * 0.35)
[x] FirePoint 상태 (PreCast 종료 시 데미지 적용 — 순간 전환)
[x] Cooldown 상태 (후딜 = attackCooldown * 0.65)
[x] 공격 중 Move/Stop 입력 처리 (action 전환 시 updateAttack 미실행 → 스윙 취소)
[x] FirePoint 이전 취소 가능 (PreCast 중 이동/사거리 이탈 시 Ready로 리셋, 데미지 없음)
[x] FirePoint 이후 공격 발생 보장 (데미지가 FirePoint에서 즉시 확정 후 Cooldown)
```

### 완료 기준

```text
- 선딜/발사/후딜이 분리된다.
- 무빙샷 구현 기반이 생긴다.
```

---

## Epic 4.4 Projectile Manager

현재 상태: `[90% — homing 투사체 완비 / directional·전용 ProjectileData는 후속]`

### Task

```text
[x] Projectile Entity 타입 추가 (GameWorld가 m_projectiles로 보관·업데이트)
[~] ProjectileData 추가 (전용 struct 대신 발사 시 damage/weaponType/speed 전달)
[~] Instant/Homing/Directional 타입 구분 (Homing 구현; Instant=근접 즉시타; Directional 후속)
[x] 발사 위치 계산 (origin = 유닛 위치)
[x] 목표 위치/목표 Entity 저장 (m_target + lastKnownTargetPos, 타겟 사망 시 마지막 위치로)
[x] 매 Tick 위치 갱신 (GameWorld::updateProjectiles → Projectile::tick)
[x] 충돌 또는 도착 시 데미지 적용 (hit radius 도달 시 damageMultiplier 적용 takeDamage)
[x] 투사체 제거 (expired 제거)
```

### 완료 기준

```text
- 원거리 공격 시 투사체가 생성되고 목표에 도달하면 데미지가 들어간다.
```

---

## Epic 4.5 AoE / Splash

현재 상태: `[95% — Splash 피해/낙폭/피아 정책 구현 확인 / splash 전용 spatial query 전환은 후속]`

### Task

```text
[x] SplashData 추가 (CombatTypes.hpp SplashRadii; UnitStaticData.splash, marine 기본값)
[x] 중심/중간/외곽 반경 추가 (inner/mid/outer = 100%/50%/25%, outer==0이면 단일타격)
[~] Spatial Query로 범위 내 대상 검색 (현재 GameWorld::applySplashDamage는 m_elements 순회, WorldRuntimeServices spatial grid 재사용은 후속)
[x] 거리별 데미지 배율 적용 (splashFalloff × damageMultiplier 적용 takeDamage)
[x] 아군 피해 여부 정책 추가 (적 팀만 피격; 아군·중립 자원 제외)
```

### 완료 기준

```text
- splash가 설정된 원거리 공격이 명중하면 착탄 지점 주변의 적들이 거리별로 피해를 입는다.
- 아군과 중립 자원은 splash 피해를 받지 않는다.
```

---

# 8. Phase 5. Economy & Tech

## 목표

```text
자원을 모으고 병력을 양산하는 거시 경제 체계를 완성한다.
```

---

## Epic 5.1 자원 UI

현재 상태: `[100%]`

### 추가 Task

```text
[x] 자원 변경 이벤트 기반 UI 갱신 (recomputeSupply가 매 틱 스냅샷 비교 → 변경 시에만 처리)
[x] 자원 부족 시 빨간색 표시 (인구 ≥ 수용량이면 Food pill 값 빨강 kDanger)
[x] 인구수 표시 추가 (foodUsed = 생존 유닛 + 생산 큐 식량, army = 생존 전투 유닛 수를 실시간 집계)
[x] 자원 증가/감소 로그 디버그 출력 (logResourceChange가 팀별 gold/wood/food/army 델타 출력)
```

---

## Epic 5.2 자원 소비

현재 상태: `[100% — 버티컬 슬라이스 범위. 업그레이드 콘텐츠 자체가 없어 연결 대상 없음, 프레임워크는 준비됨]`

### Task

```text
[x] Cost 구조 추가 (Cost{gold,wood,food} — supply 대신 food)
[x] CanAfford 함수 추가 (PlayerResourceState::canAfford)
[x] PayCost 함수 추가 (pay)
[x] RefundCost 함수 추가 (refund)
[x] 생산/건설/업그레이드에 연결 (생산·건설 연결 완료. 업그레이드/연구 콘텐츠가 없어 비용 연결 대상이 없음 — TechTreeValidator.canResearch + Requirement.requiredUpgrades로 추후 추가 시 즉시 연결 가능)
[x] 자원 부족 시 명령 거부
```

### 예시 구조

```cpp
struct Cost
{
    int gold;
    int wood;
    int supply;
};
```

### 완료 기준

```text
- 자원이 부족하면 생산/건설 불가
- 성공 시 자원이 차감됨
```

---

## Epic 5.3 건물 Footprint

현재 상태: `[100% — footprint 점유를 캐시 그리드로 정밀화(구조물 추가/파괴 시 재구성), isCellOccupied O(1)]`

### Task

```text
[x] BuildingStaticData에 footprint 크기 추가
[x] 건물 생성 시 Grid 점유 처리 (isCellOccupied가 footprint 전체 셀 반영)
[x] 건물 파괴 시 Grid 점유 해제 (Dead 건물은 점유에서 제외 — 자동)
[x] Pathfinding walkability 갱신 (isBlockedDynamic→A*, addElement의 collisionVersion bump로 캐시 무효화)
[x] 건설 중인 건물도 막힘 처리 (완성 전에도 점유 — 통과 불가로 정책 결정)
```

### 완료 기준

```text
- 건물이 차지한 타일을 유닛이 통과하지 못한다.
```

---

## Epic 5.4 TechTreeValidator

현재 상태: `[100% — 검증기/게이트 완비. 업그레이드는 콘텐츠가 없어 canResearch는 구조만 준비(UnknownUpgrade 반환)]`

### Task

```text
[x] Requirement 구조 추가 (core/data/TechTree.hpp: Requirement{requiredBuildings, requiredUpgrades})
[x] requiredBuildings 추가 (Building/Unit static data + units.json/buildings.json requirements 파싱)
[x] requiredUpgrades 추가 (UpgradeType enum + Requirement.requiredUpgrades — 콘텐츠는 아직 없음)
[x] CanProduce 검사 (TechTreeValidator::canProduce → handleTrainCommand에서 게이트)
[x] CanBuild 검사 (TechTreeValidator::canBuild → handleBuildCommand, hasBuildingRequirements 위임)
[x] CanResearch 검사 (TechTreeValidator::canResearch — 업그레이드 정의 추가 전까지 UnknownUpgrade)
[x] UI에서 잠금 표시 (생산 가능 건물의 Train 버튼이 미완성/조건 미충족 시 회색 비활성)
```

### 완료 기준

```text
- 병영이 없으면 병사를 생산할 수 없다. ✅ (canProduce + 선택 건물 생산 목록)
- 선행 건물이 없으면 고급 건물을 지을 수 없다. ✅ (canBuild가 requirements 검사)
```

---

# 9. Phase 6. UI & Fog of War

## 목표

```text
상황 파악과 조작을 극대화하는 UI/UX를 완성한다.
```

---

## Epic 6.1 Wireframe

현재 상태: `[100%]`

### 추가 Task

```text
[x] 다중 선택 초상화 표시 (UpdateHudSelection.portraits → drawSelectionPortraits 그리드, 종류별 테두리+HP 틴트바)
[x] 선택 유닛 HP 바 표시 (단일 선택 시 초상화 아래 HP 바, 비율별 녹/황/적)
[x] 생산 중인 건물 진행도 표시 (trainProgress01 + 큐 개수 → drawLabeledProgress)
[x] 건설 중인 건물 진행도 표시 (buildProgress01 → drawLabeledProgress)
[x] 공격력/방어력 아이콘 표시 (Icon_04/05 아이콘 + 수치)
```

---

## Epic 6.2 Minimap

현재 상태: `[100% — 데이터 기반 미니맵 + 클릭 인터랙션]`

### Task

```text
[x] 맵 지형 축소 렌더링 (UpdateMinimap.fog 그리드를 셀 단위로 타일 색 렌더)
[x] 아군 유닛 점 표시 (dots team=0 파랑)
[x] 적군 유닛 점 표시 (dots team=1 빨강, FoW로 가려진 적은 제외)
[x] 자원 점 표시 (dots team=2 금색)
[x] 카메라 viewport 사각형 표시 (camU/V/W/H 정규화 사각형)
[x] 미니맵 좌클릭 시 카메라 이동 (MinimapCommand left → camera.setPosition)
[x] 미니맵 우클릭 시 선택 유닛 명령 전달 (MinimapCommand right → issueWorldOrderAtWorld)
[x] Fog of War 반영 (미니맵이 fog 상태로 미탐색/탐색/시야 틴트)
```

### 완료 기준

```text
- 미니맵으로 카메라 이동 가능 ✅
- 미니맵에서 우클릭 명령 가능 ✅
```

### 완료 기준

```text
- 미니맵으로 카메라 이동 가능
- 미니맵에서 우클릭 명령 가능
```

---

## Epic 6.3 Fog of War

현재 상태: `[100% 기능 — 완료 기준 충족. 마스크 캐싱/Dirty 추적은 후속 최적화]`

### Task

```text
[x] Player별 exploredTiles 추가 (FogOfWar State::Explored)
[x] Player별 visibleTiles 추가 (FogOfWar State::Visible)
[~] 시야 반경별 마스크 캐싱 (현재 매 틱 revealCircle 재계산 — 32x32 규모라 충분, 마스크 캐싱은 후속 최적화)
[~] 유닛 이동 시 시야 Dirty 처리 (매 틱 전체 재계산이라 Dirty 추적 불필요 — 대형 맵 시 후속)
[x] Dirty 유닛 기준 visibleTiles 갱신 (updateFog가 매 틱 resetVisible + 플레이어 유닛/건물 reveal)
[x] 렌더링 마스크 적용 (GameUIManager가 미탐색=불투명/탐색=반투명 shroud DrawRect를 World 레이어에 emit)
[x] 적 유닛 보임/숨김 처리 (시야 밖 Enemy 요소의 ViewModel·미니맵 점 제외)
[x] 건물 마지막 위치 잔상 처리 여부 결정 (잔상 미표시로 결정 — 시야 밖 적 건물은 숨김. 추후 explored 잔상은 옵션)
```

### 완료 기준

```text
- 유닛 주변만 현재 시야로 보인다. ✅
- 한 번 본 지역은 흐리게 유지된다. ✅ (Explored 반투명 shroud)
- 시야 밖 적 유닛은 보이지 않는다. ✅
```

### 완료 기준

```text
- 유닛 주변만 현재 시야로 보인다.
- 한 번 본 지역은 흐리게 유지된다.
- 시야 밖 적 유닛은 보이지 않는다.
```

---

## Epic 6.4 Command Card

현재 상태: `[100% — 선택 종류별 명령 버튼 동적 구성 + 생산/건설 서브메뉴 + 조건/자원 미충족 잠금]`

### Task

```text
[x] 선택 대상 기준 사용 가능한 명령 목록 생성 (UpdateHudSelection.kind/canProduce → SfmlHudOverlay)
[x] 3x3 버튼 UI 생성 (기존 그리드 재사용, 동적 개수)
[x] Move/Attack/Stop/Hold/Patrol 버튼 연결 (전투/워커 종류별)
[x] Worker 선택 시 Build 버튼 표시 (Build submenu → 건물 타입 선택)
[x] 생산 건물 선택 시 생산 버튼 표시 (trainOptions → 유닛 타입별 Train)
[x] 버튼 Hotkey 연결 (HUD 버튼·핫키 모두 GameplayInputCommand 경유로 동일 경로)
[x] 비활성 버튼 잠금 표시 (조건 미충족=TechTreeValidator, 자원 부족=trainAffordable → HudCommandButton.locked 회색·비클릭)
```

### 완료 기준

```text
- 선택한 대상에 따라 하단 명령 버튼이 바뀐다. ✅
```

---

# 10. Phase 7. Map / Save / Replay

## 목표

```text
맵 로딩, 저장/불러오기, 리플레이 기반을 구축한다.
```

---

## Epic 7.1 Tiled 맵 로딩

현재 상태: `[100% — JSON 네이티브 + Tiled .tmx(tmxlite) 임포트. loadMap이 확장자로 분기]`

### Task

```text
[x] .tmx 파싱 안정화 (vendored tmxlite로 tmx::Map::load, loadMap이 .tmx 확장자 감지 → loadTmxMap)
[x] TileLayer 로딩 (tmx::TileLayer::getTiles 순회)
[x] ObjectLayer 로딩 (tmx::ObjectGroup::getObjects, class=building/unit/resource)
[x] Collision Layer 로딩 (이름에 "collis" 포함된 타일 레이어의 비-0 gid → blockedTiles)
[x] Resource Spawn Point 로딩 (class=resource + kind=gold/wood)
[~] Player Start Point 로딩 (building/unit를 좌표에 직접 배치. 별도 "start" 마커는 파싱은 하되 현재 미사용)
[x] Neutral Object 로딩 (자원은 중립, team=neutral 객체 처리)
[x] MapData를 World로 변환 (기존 setupInitialWorld가 MapData→World 변환; .tmx가 MapData를 채움)
```

### 완료 기준

```text
- Tiled에서 만든 맵으로 실제 게임을 시작할 수 있다. ✅ (data/maps/tiled_skirmish.tmx 샘플; 시나리오 경로를 .tmx로 지정)
```

## Epic 7.2 Save / Load

현재 상태: `[100% 핵심 — 완료 기준 충족. 유닛 명령 큐/Fog 스냅샷은 후속]`

### Task

```text
[x] SaveGameData 구조 정의 (JSON: tick/players/units/buildings/resources)
[x] currentTick 저장 (GameWorld::setCurrentTick로 복원)
[x] PlayerState 저장 (팀별 gold/wood/foodUsed/foodCapacity/army)
[x] Entity 목록 저장 (살아있는 unit/building/resource 열거)
[x] 각 Entity 상태 저장 (type/team/pos/hp; 건물 completed)
[~] CommandQueue 저장 (유닛 명령 큐 미저장 — 로드 시 Idle. 후속)
[x] ProductionQueue 저장 (건물 trainQueue → 로드 시 trainUnit 재투입)
[x] ResourceNode 상태 저장 (remaining → setRemaining 복원)
[~] Fog 상태 저장 (미저장 — 로드 후 다음 틱 updateFog가 재계산하므로 불필요)
[x] Load 시 World 복원 (restartMatch 경로 재사용해 엔티티 재생성 + 상태 복원)
```

### 완료 기준

```text
- 저장 후 불러오면 같은 상태에서 이어서 플레이 가능하다. ✅ (F5 저장 / F9 로드, 경제·건물·유닛·자원 복원)
```

### 완료 기준

```text
- 저장 후 불러오면 같은 상태에서 이어서 플레이 가능하다.
```

---

## Epic 7.3 World Hash

현재 상태: `[100% 핵심 — 완료 기준 충족. 명령/생산 큐 포함은 후속]`

### Task

```text
[x] WorldHash 함수 추가 (GameWorld::worldHash, FNV-1a 64bit)
[x] EntityId 정렬 후 해시 (entityId().index 정렬 후 순회 — 반복 순서 무관)
[~] 위치/HP/상태/명령 큐 포함 (위치(정수화)/HP/액션/팀 포함. 명령 큐는 후속)
[x] PlayerResource 포함 (gold/wood/foodUsed/foodCapacity/army)
[~] ProductionQueue 포함 (현재 미포함 — 후속)
[x] RandomSeed 포함 (프로젝트에 RNG 없음 → 시드 불필요, 결정성 영향 없음)
[x] 렌더링/UI 상태 제외 (시뮬레이션 상태만 해시)
[x] DebugOverlay에 Hash 표시 (F3 토글, 좌상단 tick + hash 텍스트)
```

### 완료 기준

```text
- 같은 상태는 같은 Hash를 가진다. ✅ (정수화로 부동소수 잡음 제거)
```

### 완료 기준

```text
- 같은 상태는 같은 Hash를 가진다.
```

---

## Epic 7.4 Replay

현재 상태: `[90% — 기록/재생/해시검증 완비. 재생 속도 조절만 후속]`

### Task

```text
[x] PlayerCommand 로그 기록 (acceptPlayerCommand가 14종 명령을 직렬화 기록)
[x] Tick 번호와 함께 저장 (ReplayEntry{tick, cmd-json})
[x] 초기 맵/시드 저장 (ReplayLog.mapPath; 프로젝트에 RNG 없어 시드 불필요)
[x] Replay 재생 모드 추가 (ReplayMode::Play; F7 = 로드+초기상태 복귀+재생)
[x] 입력 대신 로그 명령 실행 (tick 시작 시 applyReplayCommands 재투입, 재생 중 라이브 입력은 게이트로 무시)
[~] 재생 속도 조절 (미구현 — 틱 속도는 LogicThread 고정. 후속)
[x] WorldHash 비교 (30틱마다 체크포인트 기록, 재생 시 비교해 divergence 로그)
```

### 완료 기준

```text
- 플레이한 경기를 명령 로그만으로 다시 재생할 수 있다. ✅ (결정적 시뮬레이션 전제; WorldHash로 divergence 검출)
```

### 완료 기준

```text
- 플레이한 경기를 명령 로그만으로 다시 재생할 수 있다.
```

---

# 11. Phase 8. AI / Polish / Optimization

## 목표

```text
게임 완성도, 반응성, 성능, 연출 품질을 높인다.
```

---

## Epic 8.1 전술 AI

현재 상태: `[100%]`

### Task

```text
[x] AI 빌드 오더 상태 추가
[x] AI 자원 채집 명령
[x] AI 생산 명령
[x] AI 병력 집결 지점
[x] AI 공격 타이밍 판단
[x] AI 방어 판단
```

### 초기 AI 상태

```text
Opening
 ↓
Gather
 ↓
BuildBarracks
 ↓
ProduceArmy
 ↓
Attack
 ↓
Rebuild
```

---

## Epic 8.2 사운드

### Task

```text
[x] 선택 사운드
[x] 이동 명령 사운드
[x] 공격 사운드
[x] 피격 사운드
[x] 사망 사운드
[x] 생산 완료 사운드
[x] 건설 완료 사운드
[x] 자원 부족 사운드
```

---

## Epic 8.3 이펙트 / 데칼

### Task

```text
[x] 공격 이펙트
[x] 피격 이펙트
[x] 사망 이펙트
[x] 폭발 이펙트
[x] 건설 먼지 이펙트
[x] 자원 채집 이펙트
[x] 혈흔/그을림 데칼
```

---

## Epic 8.4 성능 최적화

### Task

```text
[x] Spatial Grid 도입
[x] 타겟 탐색 최적화
[x] Pathfinding 요청 제한
[x] Projectile Pool
[x] Effect Pool
[x] Render Batch
[x] UI 갱신 빈도 제한
[x] DebugOverlay 토글화
```

---

# 12. Sprint 계획

## Sprint 1. 자원 채집 완성

### 작업 순서

```text
[x] WorkerGatherState 추가
[x] GatherCommand 추가
[x] ResourceNode 예약 추가
[x] Worker Gather FSM 추가
[x] Drop-off 건물 탐색 추가
[x] PlayerResource 증가 연결
```

### 완료 결과

```text
Worker가 Gold/Wood를 실제로 채집하고 타운홀에 반납한다.
```

---

## Sprint 2. 생산 완성

### 작업 순서

```text
[x] Cost 구조 추가
[x] CanAfford / PayCost 추가
[x] ProductionQueue 추가
[x] 생산 진행도 Tick 처리
[x] 유닛 스폰 위치 계산
[x] RallyPoint 이동 연결
```

### 완료 결과

```text
건물에서 자원을 소비해서 병사를 생산한다.
```

---

## Sprint 3. 건설 완성

### 작업 순서

```text
[x] BuildingStaticData 추가
[x] Build Preview 추가
[x] PlacementValidator 추가
[x] ConstructionSite 추가
[x] Worker Build FSM 추가
[x] 완성 건물 전환
```

### 완료 결과

```text
Worker가 새 건물을 지을 수 있다.
```

---

## Sprint 4. 작은 게임 완성

### 작업 순서

```text
[x] AI Wave Attack 추가
[x] TownHall 승패 조건 추가
[x] 결과 UI 추가
[x] 테스트 맵 구성
[~] 밸런스 1차 조정 (플레이 QA 기준 추가 튜닝 필요)
```

### 완료 결과

```text
작은 RTS 한 판이 처음부터 끝까지 플레이된다.
```

---

# 13. GitHub Issue 구성 예시

```text
[Epic] Phase 0 - Vertical Slice 완성

[Feature] Worker 자원 채집 FSM 구현
[Task] ResourceNode 예약 시스템 추가
[Task] GatherCommand 추가
[Task] Worker CarryResource 상태 추가
[Task] Drop-off 건물 탐색 로직 추가
[Task] 자원 반납 시 PlayerResource 증가 처리

[Feature] Production Queue 구현
[Task] ProductionQueueComponent 추가
[Task] 생산 비용 차감 처리
[Task] 생산 진행도 Tick 업데이트
[Task] 유닛 스폰 위치 계산
[Task] RallyPoint 이동 명령 연결

[Feature] Construction Loop 구현
[Task] BuildPreview UI 추가
[Task] PlacementValidator 구현
[Task] ConstructionSite Entity 추가
[Task] Worker Build FSM 추가
[Task] 건물 완성 전환 처리

[Feature] Basic AI 구현
[Task] AI PlayerState 추가
[Task] Wave Attack 생성
[Task] Player TownHall 탐색
[Task] AttackMove 명령 발행

[Feature] Victory / Defeat 구현
[Task] TownHall 파괴 감지
[Task] 승리 조건 검사
[Task] 패배 조건 검사
[Task] Result UI 표시
```

---

# 14. 지금 가장 먼저 할 일

현재 소스 기준 핵심 로드맵은 완료되었고, 남은 작업은 기능 추가보다 검증/정책/완성도 보강이다.

```text
1. 전체 플레이 QA 패스
   - 선택/명령/채집/건설/생산/전투/AI/승패/FoW/미니맵/Save/Replay를 한 판 흐름으로 검증
2. stale 후속 정책 결정
   - RallyPoint UI 표시
   - 모든 건물 파괴 시 패배
   - 건설 가능 지형 태그/아군 건물 근처 조건
   - 일반 InvalidCommand 사운드/커서 이벤트
3. 결정론 보강
   - 공격 사거리 Fixed 전환
   - 투사체 Fixed 전환
   - Local Avoidance EntityId 순서 처리
4. Save/Replay 심화
   - 유닛 CommandQueue 저장
   - WorldHash에 명령/생산 큐 포함
   - Replay 재생 속도 조절
5. 폴리시/밸런스 마감
   - 큰 맵 기준 FoW 캐싱/Dirty 추적 필요성 재평가
   - 사운드 synthesized tone을 실제 에셋으로 교체할지 결정
```

작업 순서는 다음이 가장 안전하다.

```text
QA 체크리스트 작성/실행
 ↓
실패/불편 항목 수정
 ↓
Save/Replay/Fixed 결정론 보강
 ↓
밸런스/에셋/성능 마감
```

---

# 15. 최종 목표

본 로드맵의 1차 완료 목표는 현재 소스 기준 달성되었습니다.

```text
일꾼이 자원을 채집하고,
자원으로 건물을 짓고,
건물에서 유닛을 생산하고,
생산된 유닛으로 적을 공격하고,
적 타운홀을 파괴하면 승리하는 작은 RTS를 완성한다.
```

이후 다음 시스템은 확장/고도화 대상으로 남습니다.

```text
- Fog of War 최적화
- Minimap polish
- Command Card polish
- Upgrade 콘텐츠
- Projectile directional/Fixed 고도화
- Advanced AI 튜닝
- Save / Load 심화
- Replay UX/검증 고도화
- Multiplayer Lockstep
```

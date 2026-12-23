# 10. 테스트 전략

> **규범 문서.** 변경을 검증하는 방법을 정의합니다.
> 이 문서의 하네스가 [03. 결정론 규약](03-DETERMINISM.md)의 불변식을 기계적으로 검사합니다.

---

## 1. 왜 이게 중요한가

리팩터링은 **"동작을 바꾸지 않는 변경"** 입니다.
그것을 증명하는 장치가 없으면 리팩터링이 아니라 재작성입니다.

앞으로 할 작업의 상당 부분이 리팩터링입니다 — `Unit`을 컴포넌트로 쪼개고, enum을 없애고,
105 KB짜리 매니저를 분해합니다. 이걸 "동작이 같은지 눈으로 확인"하는 건 불가능합니다.

그래서 **안전망이 코드 작업보다 먼저**입니다.

---

## 2. 테스트 레벨

| 레벨 | 대상 | 속도 | 언제 돌리나 |
|---|---|---|---|
| **L1 단위** | 순수 계산 — Fixed 수학, 데미지 공식, 검증기, 직렬화 | ms | 매 빌드 |
| **L2 headless 계약** | 데이터 로딩, 맵 로딩, 테크트리, 리플레이 라운드트립 | 초 | 매 빌드 |
| **L3 결정론 회귀** | 해시 재현성, Save/Load, 리플레이 divergence | 수십 초 | 매 커밋 |
| **L4 성능 예산** | 틱 시간, A* 예산, 대형 맵 | 수십 초 | 매 커밋 |
| **L5 수동 QA** | 실제 조작감, 시각·청각 피드백 | 30분 | 릴리스 전, 큰 변경 후 |

L1~L4는 자동, L5는 사람이 합니다. **L5가 L1~L4를 대신할 수 없고, 그 반대도 마찬가지입니다.**

---

## 3. 현재 상태

```text
있음:  tests/rts_headless_smoke.cpp  (CTest 연결)
         - 런타임 JSON 로딩
         - JSON / TMX 맵 로딩
         - 테크트리 선행 조건과 데이터 id 해석
         - 리플레이 명령 직렬화, 메타데이터·해시 체크포인트 저장/복원
         - Fixed 이동 커널
         - portfolio 맵 60틱 실행, 카메라·맵 경계·구조물 clearance
         - portfolio 맵 90틱 틱 예산

추가됨 (2026-09-21):
       tests/rts_sim_check.cpp      결정론 회귀 하네스 (L3)
       tests/golden/portfolio.json  골든 해시 기준값
       CTest: det_golden_portfolio / det_repeat_run / det_save_load / det_replay_divergence

추가됨 (2026-11-04, 2026-12-23 통합):
       tests/rts_sim_scenarios.cpp  게임플레이 시나리오 (채집~승리, 세이브/로드, 리플레이, 4인 · 동맹)
       tests/sim/SimHarness.hpp     시나리오용 하네스. 새 규칙 테스트는 여기에 추가한다
       CTest: rts_sim_scenarios / data_validate

없음:  L1 단위 테스트 분리 (현재 smoke에 섞여 있음)
       L4 성능 예산의 수치 기준선
```

CTest 는 모두 7개이고, 창과 렌더러 없이 `RTS_HEADLESS_ONLY=ON` 으로도 돌릴 수 있습니다([11](11-BUILD-AND-RELEASE.md) 2장).

**골든 해시는 최초 1회 직접 채워야 합니다** — 값은 실행해 봐야 나옵니다.
절차는 `tests/golden/README.md`에 있습니다. 채우기 전에 `--repeat`이 통과하는지
반드시 먼저 확인하십시오. 지금 코드가 이미 비결정적이라면 그 값을 골든으로 박는 순간
기준 자체가 무의미해집니다.

---

## 4. 안전망 — L3 구현 계획

### 4.1 골든 해시

```text
tests/golden/portfolio.json
{
  "map": "data/maps/portfolio.tmx",
  "hashes": { "0": "0x...", "30": "0x...", "90": "0x..." },
  "recordedAt": "2026-09-21",
  "note": "리팩터링 회귀 기준값. 게임을 의도적으로 바꿨을 때만 갱신한다."
}
```

기준값을 **저장소에 커밋**합니다. 이게 "동작이 같다"의 정의입니다.

### 4.2 하네스 인터페이스

**별도 실행 파일 `rts_sim_check`** 입니다. `rts_headless_smoke`는 "계약이 지켜지는가"(L2)를,
`rts_sim_check`는 "같은 입력이 같은 결과를 내는가"(L3)를 봅니다. 둘의 역할을 섞지 않습니다.
그리고 이 분리 덕분에 `rts_sim_check`가 그대로 **워크샵 맵 검증 도구**가 됩니다.

```bash
rts_sim_check --map <path> --ticks N --hash-at 0,30,90 --print-hash
rts_sim_check --ticks 90 --golden tests/golden/portfolio.json
rts_sim_check --ticks 90 --repeat              # 실행 간 재현성      (D1)
rts_sim_check --ticks 90 --save-at 45          # 스냅샷 완전성        (D2)
rts_sim_check --ticks 90 --replay-roundtrip    # 명령 스트림 재현성   (D3)
rts_sim_check --replay <file>                  # 기존 리플레이 재생
rts_sim_check --ticks 90 --verbose             # 매 틱 해시
```

테스트 타깃들은 정적 라이브러리 `rts_sim`(CMake의 `RTS_SIM_SOURCES`)을 함께 링크합니다 —
소스가 추가될 때 한 곳만 고치면 됩니다.

### 4.3 CTest 케이스

```text
det_golden_portfolio     골든 해시와 일치하는가                    (D4)
det_repeat_run           2회 실행의 최종 해시가 같은가              (D1)
det_save_load            45틱에서 Save/Load 후 90틱 해시가 같은가   (D2)
det_replay_divergence    기록된 리플레이가 divergence 없이 재생되나 (D3)
```

### 4.4 실패 시 출력

```text
FAIL det_golden_portfolio
  expected 0x9A3F... at tick 90
  actual   0x71C2...
  first divergence at tick 61
    entity #42 (unit/warrior, team 1)
      position  expected (1024, 880)  actual (1024, 881)
      action    Attack == Attack
    suspect categories: movement, collision
```

**"어느 틱, 어느 엔티티, 어느 필드"** 까지 좁혀 줘야 합니다.
"해시가 다르다"만 알려주는 테스트는 디버깅에 도움이 안 됩니다.

### 4.5 부수 효과

이 하네스는 나중에 **그대로 워크샵 맵 검증 도구**가 됩니다.
맵 제작자가 자기 맵으로 같은 명령을 돌려 결정론 위반을 스스로 확인할 수 있습니다
([07. 에디터](07-EDITOR.md) 7장의 자가 진단이 이것을 내부적으로 호출합니다).
투자 대비 회수가 두 번 일어납니다.

---

## 5. L1 단위 테스트

smoke에서 분리해 별도 타깃으로 만듭니다.

```text
tests/unit/
  test_fixed.cpp          16.16 연산, length() 오버플로, stepToward
  test_combat.cpp         damageMultiplier 전체 조합, splashFalloff 경계
  test_techtree.cpp       선행 조건 만족/불만족, 순환 참조 검출
  test_dataregistry.cpp   오버레이 병합, 알 수 없는 키, 잘못된 enum
  test_replaylog.cpp      명령 직렬화 라운드트립
  [목표] test_typeid.cpp       인터닝, stableHash 안정성
  [목표] test_mappackage.cpp   매니페스트 파싱, 검증 규칙, contentHash
  [목표] test_scriptvm.cpp     샌드박스 금지 API, 인스트럭션 예산
```

### 경계값을 노립니다

```text
splashFalloff:  distance == inner, == mid, == outer, > outer
Fixed::length:  최대 좌표 조합에서 오버플로가 나지 않는가
damageMultiplier: 4 무기 x 4 장갑 = 16 조합 전부
검증기:         빈 requirements, 자기 참조, 긴 체인
```

---

## 6. L4 성능 예산

수치 기준선을 저장소에 둡니다.

```text
tests/budget/portfolio.json
{
  "maxTickMs": 30,          // 한 틱이 이보다 오래 걸리면 실패
  "avgTickMs": 8,
  "maxPathRequestsPerTick": 16
}
```

### 실측 기준선 (2026-09-21, Debug, portfolio 맵 90틱)

```text
max   0.85 ms / tick
total 66.8 ms / 90 ticks   -> 평균 0.74 ms
```

**예산(30 ms)이 실측의 35배로 매우 헐겁습니다.** 이 값은 A* 틱 스톨 사고(3.1초) 직후에
"최소한 이것보다는 빨라야 한다" 수준으로 잡은 것이라 회귀를 잡아내지 못합니다.
예를 들어 틱이 10배 느려져도 예산은 통과합니다.

지금 실측이 있으므로 **`maxTickMs`를 5 ms 정도로 조이는 것을 권합니다** — 실측의 약 6배로,
정상적인 변동은 흡수하되 한 자릿수 배수의 성능 회귀는 잡습니다.
다만 Debug 빌드이고 기기·부하에 따라 흔들리므로, 조이기 전에 몇 번 더 측정해
변동폭을 확인하십시오.

### 배경

과거에 256×256 맵에서 첫 적 웨이브가 길을 찾을 때 로직 스레드가 **3.1초** 동안
월드 쓰기 락을 점유한 적이 있습니다. 원인은 A*의 동적 장애물 질의가 매번 전체 엔티티를
선형 탐색했고, 한 틱에 여러 cross-map 경로를 함께 계산한 것이었습니다.
유닛 점유 그리드를 캐시해 O(1)로 바꾸고 요청을 틱에 분산해 30ms 미만으로 줄였습니다.

**이런 회귀는 기능 테스트로는 안 잡힙니다.** 게임은 정상 동작하고 느릴 뿐입니다.
그래서 예산을 숫자로 못박아 둡니다.

---

## 7. L5 수동 QA 체크리스트

자동 테스트는 "화면에서 실제로 어떻게 보이고 들리는가"를 대신하지 못합니다.
릴리스 전과 큰 변경 후에 아래를 수행하고, 실패는 `DEVELOPMENT_LOG.md`에
**정확한 빌드, 명령, 재현 절차**와 함께 기록합니다.

### 7.1 기동

```text
[ ] CLion 번들 CMake 경로로 RTS 타깃 빌드
[ ] 저장소 루트에서 cmake-build-debug\RTS.exe 실행
[ ] DLL / 데이터 / 에셋 누락 에러 없이 로비까지 도달
```

### 7.2 코어 매치 흐름

```text
[ ] 로비에서 일반 게임 시작
[ ] 유닛 1기 선택, 박스 선택, 빈 지형 클릭으로 선택 해제
[ ] 통행 가능 지형 우클릭 — 눈에 띄는 경로 지연 없이 이동
[ ] 적 우클릭 — 대상이 죽을 때까지 공격 지속
[ ] 전투 유닛에 attack-move / patrol / stop / hold 사용
[ ] 일꾼 선택 후 금/목재 채집 — 운반, 반납, HUD 자원 증가 확인
[ ] 유효한 위치에 건물 배치 + 막힌 위치 시도 — 피드백이 분명한가
[ ] 건물에서 유닛 생산, 큐 항목 1개 취소 — 자원/인구 변화 확인
[ ] 유닛 1기와 건물 1채가 죽을 때까지 전투 — 시체/사망 상태가 명령을 막지 않는가
[ ] 승리 또는 패배까지 플레이 — 결과 오버레이와 입력 잠금 확인
[ ] 한 판 소요 시간 기록                    ← 밸런스 기준 (01-GAME-DESIGN 1장)
```

### 7.3 시야와 이동

```text
[ ] F3 디버그 오버레이 — tick / hash 텍스트가 갱신되는가
[ ] 미탐색 지역으로 이동 — 안개가 걷히고 다시 가려지는가
[ ] 카메라 팬/줌 — 월드 입력이 클릭한 위치에 맞게 매핑되는가
[ ] 미니맵으로 카메라 이동과 월드 명령 (안개 지역 포함)
[ ] 시야 밖 전투의 소리·이펙트가 재생되지 않는가   ← 정보 노출 방지
[ ] 선택/생산/자원/승패 UI 사운드는 안개와 무관하게 재생되는가
```

### 7.4 세이브와 리플레이

```text
[ ] 진행 중 F5 -> F9 — 저장 시점으로 복원되는가
[ ] 로드 후 이동/채집/건설/생산/공격 명령이 각각 동작하는가
[ ] 매치 종료 후 로비 복귀 — AppData에 리플레이 파일이 생성되는가
[ ] 리플레이 브라우저에서 최신 리플레이 재생 — 라이브 입력이 무시되는가
[ ] 리플레이가 끝까지 재생되고 마지막 프레임에서 정지하는가
[ ] 로그에 hash divergence 메시지가 없는가
```

### 7.5 맵 에디터 `[목표]`

```text
[ ] 기존 맵 열기 -> 변경 없이 저장 -> contentHash 동일
[ ] 지형 브러시로 칠하고 저장 -> 다시 열기 -> 그대로인가
[ ] 엔티티 배치 -> 테스트 플레이 -> 그 위치에 있는가
[ ] 검증 패널이 의도적으로 만든 오류를 잡는가
[ ] 테스트 플레이의 결정론 자가 진단이 동작하는가
```

### 7.6 회귀 기록 방식

```text
실패하면 다음을 기록한다:
  - 커밋 해시
  - 맵 경로
  - 사용한 명령
  - 처음 눈에 띈 잘못된 동작
  - 재현 절차 (최소 단계)

실패 하나당 수정 하나를 원칙으로 한다.
여러 개를 한 커밋에서 고치면 다음 패스가 어느 수정이 효과가 있었는지 구분할 수 없다.
```

---

## 8. CI

```text
현재: 없음 (로컬 빌드 + 수동 CTest)
목표: 커밋 푸시 시
        1. 빌드 (Debug + Release)
        2. L1 + L2 + L3 실행
        3. L4 예산 검사
        4. 실패 시 어느 레벨에서 깨졌는지 명시
```

L3가 CI에 들어가는 순간부터 **결정론 회귀가 커밋 단위로 잡힙니다.**
그 전까지는 사람이 기억해서 돌려야 하므로, 로컬에서 한 명령으로 돌아가게 만드는 것이 중요합니다.

```bash
# 목표: 이 한 줄이면 전부 검증된다
ctest --test-dir cmake-build-debug --output-on-failure
```

---

## 9. 테스트를 안 쓰는 경우

정직하게: 모든 것에 테스트를 붙이지는 않습니다.

```text
붙인다:   시뮬레이션 로직, 데이터 검증, 직렬화, 순수 계산,
          결정론에 영향을 주는 모든 것

안 붙인다: 렌더링 외형, HUD 레이아웃, 사운드 믹스, 애니메이션 타이밍
          -> 이것들은 L5 수동 QA와 스크린샷으로 확인한다
```

경계는 **"실패했을 때 조용한가"** 입니다.
조용히 실패하는 것(결정론, 직렬화, 검증)은 반드시 자동 테스트가 필요하고,
시끄럽게 실패하는 것(스프라이트가 안 보임)은 사람이 바로 알아챕니다.

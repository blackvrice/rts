# 골든 해시

리팩터링이 **동작을 바꾸지 않았다**는 것을 증명하는 기준값입니다.
배경과 규칙은 [`docs/03-DETERMINISM.md`](../../docs/03-DETERMINISM.md)와
[`docs/adr/0005-safety-net-first.md`](../../docs/adr/0005-safety-net-first.md)를 보십시오.

---

## 최초 1회: 값 채우기

`portfolio.json`의 `hashes`가 `null`로 비어 있습니다. 빌드한 뒤 한 번 실행해 채웁니다.

```powershell
$cmake = "C:\Program Files\JetBrains\CLion 2026.1.2\bin\cmake\win\x64\bin\cmake.exe"

& $cmake -S . -B cmake-build-debug -G Ninja
& $cmake --build cmake-build-debug --target rts_sim_check -- -j 4

.\cmake-build-debug\rts_sim_check.exe --ticks 90 --hash-at 0,30,90 --print-hash
```

출력의 `hashes` 블록을 `portfolio.json`에 그대로 옮겨 적고,
`recordedAt`(날짜)과 `recordedBy`(커밋 해시)를 채웁니다.

```jsonc
{
  "map": "<default>",
  "ticks": 90,
  "simVersion": 1,
  "recordedAt": "2026-09-21",
  "recordedBy": "a1b2c3d",
  "hashes": {
    "0":  "0x...",
    "30": "0x...",
    "90": "0x..."
  }
}
```

### 채우기 전에 반드시 확인할 것

**값을 기록하기 전에 `--repeat`이 통과해야 합니다.**

```powershell
.\cmake-build-debug\rts_sim_check.exe --ticks 90 --repeat
```

2회 실행의 해시가 다르면 **지금 코드가 이미 비결정적**이라는 뜻입니다.
그 상태의 값을 골든으로 박으면 기준 자체가 무의미해집니다.
실패하면 [`docs/03-DETERMINISM.md`](../../docs/03-DETERMINISM.md) 9장 체크리스트부터 보십시오.

---

## 언제 갱신하나

| 상황 | 갱신? |
|---|---|
| 리팩터링 (동작 불변 의도) | ❌ **절대 안 함.** 해시가 바뀌었다면 리팩터링이 동작을 바꾼 것이다 |
| 밸런스 수치 변경 | ✅ 갱신 + `simVersion` +1 + 커밋 메시지에 명시 |
| 전투/경제 공식 변경 | ✅ 갱신 + `simVersion` +1 |
| 틱 구조 변경 (2단계화 등) | ✅ 갱신 + `simVersion` +1 |
| 맵 데이터 변경 | ✅ 갱신 |
| 렌더링·HUD·사운드·에셋 변경 | ❌ 해시에 영향 없음. 바뀌었다면 경계가 샌 것이다 |

마지막 줄이 유용합니다 — **렌더링을 고쳤는데 해시가 바뀌면
`core` 레이어 경계가 무너졌다는 신호**입니다.

---

## 갱신 절차

```powershell
# 1. 변경 전 해시를 기록해 둔다 (커밋 메시지에 넣기 위해)
.\cmake-build-debug\rts_sim_check.exe --ticks 90 --hash-at 0,30,90 --print-hash

# 2. 변경 후 다시 뽑는다
.\cmake-build-debug\rts_sim_check.exe --ticks 90 --hash-at 0,30,90 --print-hash

# 3. --repeat 으로 여전히 결정적인지 확인한다
.\cmake-build-debug\rts_sim_check.exe --ticks 90 --repeat

# 4. portfolio.json 갱신, simVersion +1
# 5. 커밋 메시지에 "왜 바뀌었는지" 적는다
```

커밋 메시지 예:

```text
balance: 궁수 사거리 286 -> 250

원거리 유닛이 화면 밖에서 일방적으로 때리는 문제. 사거리를 줄여
근접 유닛이 접근할 여지를 만든다.

골든 해시 갱신 (의도된 게임 변경). simVersion 1 -> 2.
  tick 90: 0xAAAA... -> 0xBBBB...
```

---

## 실패했을 때

`det_golden_portfolio`가 실패하면 도구가 틱·엔티티·필드까지 좁혀서 출력합니다.

```text
[rts_sim_check] FAIL: 골든 해시 불일치
      tick     90
      expected 0x9A3F...
      actual   0x71C2...
```

원인을 더 좁히려면:

```powershell
# 실행 간에도 다른가?  (그렇다면 결정론 자체가 깨진 것)
rts_sim_check --ticks 90 --repeat

# Save/Load 가 문제인가?
rts_sim_check --ticks 90 --save-at 45

# 어느 틱부터 갈라지는가?
rts_sim_check --ticks 90 --verbose
```

`--repeat`과 `--save-at`은 두 실행을 직접 비교하므로
**어느 엔티티의 어느 필드가 다른지**와 의심 범주까지 출력합니다.

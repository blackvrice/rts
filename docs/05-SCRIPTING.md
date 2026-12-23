# 05. 트리거 스크립팅 (Lua)

> **규범 문서.** 여기서 벗어나는 스크립트는 로더가 거부하거나 런타임이 중단시킵니다.
> 상태: **계획** — 아직 구현되지 않았습니다.

Lua를 선택한 근거와 대안 검토는 [ADR-0002](adr/0002-lua-triggers.md)에 있습니다.

---

## 1. 무엇을 위한 것인가

맵 제작자가 **이 맵에서만 일어나는 일**을 정의하는 수단입니다.

```text
- 30초마다 적 웨이브가 몰려온다
- 특정 지역을 3분간 지키면 승리한다
- 플레이어가 다리를 건너면 매복이 발동한다
- 자원이 바닥나면 보급 상자가 떨어진다
```

엔진은 "우클릭이 이동 명령"처럼 **모든 맵에서 같아야 하는 것**만 소유합니다([00](00-OVERVIEW.md) 1장).

---

## 2. 왜 계약이 필요한가

이 프로젝트의 핵심 자산은 결정론 + 리플레이 + WorldHash입니다.
Lua를 기본값 그대로 쓰면 이걸 전부 깹니다.

```text
pairs()의 순회 순서는 해시 주소 의존    -> 실행마다, 빌드마다 다름
Lua number는 기본 double                -> 스크립트가 만든 좌표가 부동소수로 유입
math.random은 VM 전역 상태              -> 리플레이 재현 불가
클로저/업밸류에 담긴 상태는 세이브에 안 들어감 -> Save/Load 후 시나리오가 어긋남
io / os / require                       -> 워크샵 맵이 곧 임의 코드 실행
```

그래서 Lua 자체는 쓰되 **언어 수준에서 제약을 강제**합니다.
이 계약을 지금 세워두면 나중에 lockstep 멀티플레이어로 갈 길이 열려 있고, 어기면 영구히 닫힙니다.

---

## 3. 결정론 계약

### 3.1 샌드박스

```text
허용:  assert, error, ipairs, pcall, xpcall, select, tonumber, tostring, type
       string.* (전체)
       table.insert / remove / concat / sort  (sort는 전순서 비교자 필수)
       math.* (random, randomseed 제외)
       coroutine.*  (rts.wait 구현용)

금지:  io, os, package, require, dofile, loadfile, load, loadstring, debug
       collectgarbage, rawset, rawget, rawequal, setmetatable, getmetatable
       pairs, next          <- 순회 순서가 비결정적이므로 제거
       math.random, math.randomseed   <- rts.random으로 대체

전역:  _G는 읽기 전용 프록시. 스크립트가 만드는 전역 변수는 맵별 샌드박스 테이블에 격리.
```

`pairs`/`next` 제거가 가장 낯선 부분입니다. 대신 엔진이 **정렬이 보장된 배열**만 돌려주고
스크립트는 `ipairs`로만 순회합니다. 연관 배열이 필요하면 `rts.state`의 타입 저장소를 씁니다.

### 3.2 수치

```text
- Lua 5.4의 정수 서브타입만 사용한다. API 인자에 float이 오면 error.
- 소수가 필요한 값은 "밀리 단위 정수"로 표현한다.  1.5 타일 -> 1500
- 나눗셈은 // (정수 나눗셈)만. / 는 린터가 경고한다.
- 좌표는 전부 타일 단위 정수. 월드 좌표가 필요하면 rts.toWorld(tile)을 쓴다.
- 시간은 전부 틱 단위 정수. 초 단위 API를 제공하지 않는다.
    30틱 = 1초. rts.seconds(2) -> 60 같은 헬퍼만 허용.
```

마지막 줄이 중요합니다. `wait(2.5)` 같은 API를 주면 곧바로 부동소수가 들어옵니다.

### 3.3 실행 모델

```text
- 스크립트는 로직 스레드에서만, 틱 경계에서만 실행된다. 렌더/오디오 스레드 접근 금지.
- 틱 내 실행 순서: (priority ASC, scriptFile ASC, registrationIndex ASC) 고정 정렬.
- 실행 시점은 틱 내 한 곳: 명령 dispatch 이후, 시스템 tick 이전.
- 스크립트가 월드를 직접 변경하지 않는다.
    rts.* 액션은 LogicCommand를 큐에 넣고, 다음 틱의 dispatch에서 적용된다.
    -> 리플레이 · 해시 · 네트워크와 같은 경로를 탄다.   ★ 이 설계가 전체의 핵심
- rts.units.query()는 항상 EntityId 오름차순 배열을 반환한다.
- rts.random(n)은 (mapContentHash, matchSeed, tick, callIndex)로 결정되는
  counter-based PRNG. 전역 상태가 없으므로 Save/Load와 리플레이에서 자동 재현된다.
```

### 3.4 상태 저장

```text
- 틱을 넘어 유지되어야 하는 값은 반드시 rts.state에 넣는다.
    rts.state.set("wave", 3)      -- int | bool | string | EntityId 배열만
    rts.state.get("wave", 0)
- rts.state는 엔진이 소유한다. Save/Load에 포함되고 WorldHash에도 포함된다.
- 클로저 / 업밸류 / 모듈 지역변수에 담긴 상태는 저장되지 않는다.
  Load 시 VM을 새로 만들고 main.lua를 처음부터 재실행한 뒤 rts.state만 복원한다.
```

**이 제약을 제작자가 어겼는지 자동으로 알려줘야 합니다.**
에디터의 테스트 플레이가 "임의 시점 Save -> Load -> 해시 비교"를 자동 수행하고,
불일치 시 "스크립트가 rts.state 밖에 상태를 보관하고 있습니다"를 경고합니다.
이 장치가 없으면 제작자는 워크샵에 올린 뒤에야 문제를 알게 됩니다.

### 3.5 예산과 안전

```text
- lua_sethook(LUA_MASKCOUNT)으로 틱당 인스트럭션 상한 (기본 200k, 매니페스트로 조정).
  ★ 시간이 아니라 명령 수 기준이므로 기기 성능과 무관하게 결정적이다.
- 커스텀 allocator로 메모리 상한 (기본 8 MB).
- 상한 초과 시: 해당 트리거 비활성화 + 로그 + HUD 경고. 게임은 계속된다(크래시 금지).
- 스크립트 error는 매치를 죽이지 않는다. 해당 트리거만 꺼지고 사유가 기록된다.
- 컴파일된 바이트코드 로드 금지 (소스만 허용).
```

---

## 4. API

### 4.1 스케치

```lua
-- scripts/main.lua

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

-- 특정 영역을 3기 이상으로 점령하면 승리
rts.every(30, function()
    local held = rts.units.query{ owner = 0, region = "victory_point" }
    if #held >= 3 then
        rts.game.win(0)
    end
end)
```

### 4.2 함수 목록

| 그룹 | 함수 |
|---|---|
| 스케줄 | `rts.every(ticks, fn)` · `rts.after(ticks, fn)` · `rts.on(event, fn)` · `rts.wait(ticks)` |
| 조회 | `rts.units.query{owner, type, region, tag, alive}` · `rts.units.byTag(tag)` · `rts.units.count{...}` |
| 조작 | `rts.units.create / kill / damage / move / order / setOwner / setTag` |
| 플레이어 | `rts.player.resources.add / set / get` · `rts.player.setAlliance` · `rts.player.supply` |
| 월드 | `rts.region(name)` · `rts.terrain.get(x, y)` · `rts.terrain.setFlags(x, y, mask)` |
| UI | `rts.ui.message` · `rts.ui.objective` · `rts.ui.ping` · `rts.ui.centerCamera` |
| 게임 | `rts.game.win / lose / draw` · `rts.game.tick()` · `rts.random(n)` |
| 상태 | `rts.state.get / set / has / clear` |
| 변환 | `rts.toWorld(tile)` · `rts.toTile(world)` · `rts.seconds(n)` |

### 4.3 이벤트

| 이벤트 | 페이로드 |
|---|---|
| `unit_created` | `{ id, type, owner, tile, tag }` |
| `unit_destroyed` | `{ id, type, owner, tile, tag, killerOwner }` |
| `building_completed` | `{ id, type, owner, tile, tag }` |
| `resource_depleted` | `{ id, type, tile }` |
| `region_enter` / `region_exit` | `{ region, id, owner }` |
| `match_start` | `{}` |
| `tick` | `{ tick }` — 매 틱. 예산을 크게 먹으므로 `rts.every`를 권장. |

이벤트는 **틱 내에서 큐잉되고 다음 틱의 스크립트 단계에서 일괄 처리**됩니다.
즉시 콜백이 아닙니다 — 시스템 실행 도중 스크립트가 끼어들면 순서가 복잡해지고 결정론 감사가 어려워집니다.

---

## 5. 리플레이와의 관계

두 가지 방식이 있고, 둘 다 씁니다.

```text
기본(authoritative):  리플레이 재생 시 스크립트를 다시 실행한다.
                      계약을 지켰다면 같은 결과가 나온다.

교차 검증(cross-check): 스크립트가 발행한 LogicCommand도 리플레이에 기록한다.
                      재생 중 "스크립트가 발행한 명령"과 "기록된 명령"이 다르면
                      스크립트가 계약을 어겼다는 뜻이므로 즉시 잡힌다.
```

두 번째가 있으면 제작자의 실수를 **정확히 어느 트리거에서** 났는지 짚을 수 있습니다.
비용은 리플레이 파일이 약간 커지는 것뿐입니다.

---

## 6. 트리거 마법사 (에디터)

Lua를 처음 보는 제작자가 막히는 지점이 있습니다.
에디터는 드롭다운으로 조건/액션을 골라 Lua 코드를 **생성**하는 마법사를 제공합니다.

```text
조건: [유닛 수]  [플레이어 0]  [>= ]  [3]  [지역: victory_point]
액션: [승리]     [플레이어 0]
                                      -> 생성된 코드를 편집기에 삽입
```

생성된 코드는 평범한 Lua이므로 그 뒤 손으로 고칠 수 있습니다.
"선언형의 편의 + 스크립트의 표현력"을 둘 다 가져가는 방식입니다.
상세는 [07. 에디터](07-EDITOR.md).

---

## 7. 구현 순서

```text
1. external/에 Lua 5.4 vendoring. 커스텀 allocator + 인스트럭션 훅.
2. core/script/ScriptVm     샌드박스 환경 구성, 표준 라이브러리 화이트리스트
3. core/script/ScriptApi    rts.* 바인딩. 모든 인자/반환은 정수 또는 문자열.
4. core/script/ScriptState  엔진 소유 지속 상태 저장소. Save/Load/WorldHash에 포함.
5. ScenarioController가 틱 고정 시점에 트리거 평가 -> LogicCommand 발행
6. 내장 승패 프리셋을 엔진 내장 Lua로 구현 (코드 경로 단일화)
7. 결정론 회귀 테스트 추가 ([10](10-TESTING.md))

완료 기준:
- 맵의 scripts/main.lua가 유닛 생성 / 승패 / 메시지를 제어한다.
- 트리거가 개입한 매치의 리플레이가 divergence 없이 재생된다.
- Save/Load 후 트리거 상태(웨이브 카운터 등)가 이어진다.
```

**선행 조건:** [02](02-ARCHITECTURE.md) 9장의 A5(규칙 계층 분해)가 먼저 끝나야 합니다.
105 KB짜리 `GameLogicManager`에 트리거 훅을 박으면 결정론 감사가 불가능해집니다.

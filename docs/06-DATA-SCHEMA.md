# 06. 데이터 스키마

> **규범 문서.** 콘텐츠를 재컴파일 없이 바꾸기 위한 JSON 계약입니다.

`[현재]` = 지금 이 형태 · `[목표]` = 전환 후 형태

---

## 1. 데이터가 사는 곳

```text
[현재]
data/
  units.json        유닛 스탯
  buildings.json    건물 스탯
  resources.json    자원 노드 스탯
  animations.json   스프라이트 클립 + 유닛→스프라이트셋 매핑
  strings/ko.json   화면 문구
  maps.json         로비에 나오는 맵의 목록
  maps/*.json       레거시 시나리오
  maps/*.tmx        레거시 Tiled 맵

[목표]
data/
  rulesets/core/    엔진 기본 룰셋 (위 4개가 여기로 이동)
    units.json  buildings.json  resources.json  tech.json  animations.json
  ai/               AI 프로필
    standard.json  easy.json  hard.json
  maps/             내장 .rtsmap 맵
```

맵 패키지 안의 `data/*.json`은 기본 룰셋 위에 **부분 덮어쓰기**됩니다([04](04-MAP-FORMAT.md) 3.1).

---

## 2. 로딩 규칙

```text
1. DataRegistry가 생성될 때 코드의 기본값을 시드한다.        [현재]
   -> [목표] 코드 기본값을 없애고 data/rulesets/core/가 유일한 진실원이 된다.
2. data/rulesets/core/*.json을 읽어 덮어쓴다.
3. 맵의 data/*.json을 읽어 다시 덮어쓴다.
4. 부분 정의를 허용한다. 빠진 필드는 이전 단계 값을 유지한다.
5. 알 수 없는 키는 무시하고 로그에 남긴다. 알 수 없는 id는 에러다.
6. 파일을 나열해 읽을 때는 반드시 이름순으로 정렬한다.  ★ 결정론
```

6번을 어기면 파일 시스템 순서가 TypeId 인터닝 순서를 바꿔 해시가 기기마다 달라집니다
([03](03-DETERMINISM.md) 4.5).

---

## 3. `units.json`

### 현재 스키마

```jsonc
{
  "units": [
    {
      "id": "warrior",                    // 필수. 문자열 id.
      "displayName": "Warrior",
      "portrait": "UI Elements/.../Avatars_02.png",   // Tiny Swords 상대 경로
      "maxHp": 120.0,
      "attackDamage": 12.0,
      "attackRange": 80.0,                // 월드 단위 (문제: 4장 참조)
      "attackCooldown": 0.75,             // 초
      "moveSpeed": 120.0,                 // 월드 단위/초
      "armor": 1.0,
      "sightRange": 8.0,                  // 64px 기준 타일 수
      "acquisitionRange": 320.0,          // 월드 단위
      "collisionRadius": 28.0,            // 월드 단위
      "buildTimeSeconds": 8.0,
      "weaponType": "normal",             // normal | pierce | siege | magic
      "armorType": "heavy",               // unarmored | light | heavy | fortified

      // 능력 — "일꾼인가"가 아니라 "무엇을 할 수 있는가"
      "canGather": false,
      "canBuild": false,
      "autoAcquiresTargets": true,
      "countsAsArmy": true,

      "goldCost": 75,
      "woodCost": 0,
      "foodCost": 1
    }
  ]
}
```

### 필드

| 필드 | 타입 | 기본 | 비고 |
|---|---|---|---|
| `id` | string | — | 필수. 소문자 + 언더스코어. 전역 고유. |
| `displayName` | string | `"Unit"` | HUD 표시명. `@` 접두사로 locale 참조 가능(목표). |
| `portrait` | string | `""` | 비면 제네릭 폴백 |
| `maxHp` | number | 100 | |
| `attackDamage` | number | 10 | |
| `attackRange` | number | 64 | 대상 몸의 가장자리까지. 건물 벽에는 `collisionRadius` + 16까지만 다가갈 수 있으므로, 건물을 공격하려면 `collisionRadius` + 18 이상이어야 한다 |
| `attackCooldown` | number | 0.8 | 초 |
| `moveSpeed` | number | 120 | |
| `armor` | number | 0 | 데미지에서 차감 |
| `sightRange` | number | 8 | 64px 기준 타일 수. 맵의 `tileSize`와 상관없다 |
| `acquisitionRange` | number | 320 | 명령 없이 싸울 적을 알아채는 거리(월드 단위). `attackRange`가 더 길면 그쪽을 쓴다 |
| `collisionRadius` | number | 28 | 충돌 원 반경 |
| `buildTimeSeconds` | number | 8 | 생산 소요 |
| `weaponType` | enum str | `normal` | [01](01-GAME-DESIGN.md) 상성표 |
| `canGather` | bool | `false` | 자원을 채집할 수 있다. 채집 스프라이트 변형도 이 값으로 고른다 |
| `canBuild` | bool | `false` | 건물을 짓고 수리할 수 있다 |
| `autoAcquiresTargets` | bool | `true` | idle 상태에서 스스로 적을 찾아 교전한다. 끄면 명령받은 전투만 한다 |
| `countsAsArmy` | bool | `true` | 병력 수 집계와 AI 전투 판단에 포함된다 |
| `armorType` | enum str | `light` | |
| `goldCost` / `woodCost` / `foodCost` | int | 0 | |

### 목표 스키마 `[목표]`

```jsonc
{
  "units": {
    "worker": {
      "displayName": "@unit.worker.name",
      "components": ["move", "gather", "build"],   // ★ 능력을 데이터가 정한다
      "maxHp": 70,
      "moveSpeed": 110,
      "sightRange": 8,
      "collisionRadius": 26,
      "cost": { "gold": 50, "wood": 0, "food": 1 },
      "buildTimeTicks": 360,                        // 초 대신 틱
      "gather": { "carryCapacity": 10 },
      "build":  { "speedMultiplier": 100 }          // 백분율 정수
    },
    "archer": {
      "components": ["move", "attack"],
      "maxHp": 80,
      "attack": {
        "damage": 9, "range": 7, "cooldownTicks": 27,
        "weaponType": "pierce", "projectile": "arrow",
        "splash": { "inner": 0, "mid": 0, "outer": 0 }
      },
      "armorType": "light"
    }
  }
}
```

### 목표 스키마에서 바뀌는 것

```text
1. 배열 -> 객체. id가 키가 되어 오버레이가 자연스러워진다.
     맵이 "archer": { "damage": 14 } 만 쓰면 나머지는 기본값 유지.
2. components 목록이 능력을 결정한다.
     gather 컴포넌트가 없으면 채집 명령이 아예 성립하지 않는다.
3. 능력별 필드를 중첩한다.
     attack.* / gather.* / build.* -> 컴포넌트와 1:1 대응.
4. 시간은 초가 아니라 틱.
     0.75초는 22.5틱이다. 반올림 지점이 애매해진다. 틱으로 쓰면 애매함이 없다.
5. 거리는 전부 타일.
     현재 archer의 range 286(월드)은 타일로 몇인지 데이터만 봐서는 모른다.
     -> 타일 기준으로 통일하고 엔진이 logicTilePixels를 곱한다.
6. 부동소수를 없앤다.
     백분율·밀리 단위 정수로 표현한다. 결정론 규약과 맞춘다.
```

---

## 4. `buildings.json`

```jsonc
{
  "buildings": [
    {
      "id": "town_hall",
      "displayName": "Town Hall",
      "portrait": "Buildings/Blue Buildings/Castle.png",
      "maxHp": 1500.0,
      "footprintWidth": 4,
      "footprintHeight": 4,
      "sightRange": 10.0,
      "buildTimeSeconds": 30.0,
      "goldCost": 400,
      "woodCost": 0,
      "produces": ["worker"],           // 생산 가능한 유닛 id 목록
      "providesSupply": 20,             // 인구 상한 기여
      "isDropOff": true,
      "isMainBuilding": true,   // 이걸 모두 잃으면 패배한다                // ★ 이미 "능력 플래그"의 좋은 예
      "requirements": []                // 선행 건물 id 목록
    }
  ]
}
```

| 필드 | 타입 | 기본 | 비고 |
|---|---|---|---|
| `portrait` | string | `""` | 선택 패널의 그림. 패널은 주인의 색에 맞는 게임 속 그림(`building.<id>.<blue\|red>`)을 먼저 쓰고, 그 클립이 없을 때만 이것을 씁니다. 비면 `--validate-data`가 실패합니다 |
| `footprintWidth` / `Height` | int | 3 | 타일 수. 충돌·길찾기 점유와 동일 |
| `produces` | string[] | `[]` | 유닛 id. 비면 생산 건물이 아님 |
| `providesSupply` | int | 0 | |
| `isDropOff` | bool | false | 자원 반납 지점 |
| `requirements` | string[] | `[]` | 완성된 선행 건물 |
| `armorType` | enum str | `fortified` | 코드 기본값. JSON 노출 필요 |

**`isDropOff`가 좋은 선례입니다.** "타운홀인가"가 아니라 "반납 지점인가"를 묻습니다.
Phase 1에서 다른 enum 분기도 전부 이 형태로 바꿉니다([12](12-ROADMAP.md)).

### 목표 추가 필드 `[목표]`

```jsonc
"tags": ["main_building"],          // 승패 프리셋·트리거가 참조
"components": ["production", "dropoff", "supply"],
"rally": { "enabled": true }
```

---

## 5. `resources.json`

```jsonc
{
  "resources": [
    {
      "id": "gold",
      "displayName": "Gold Mine",
      "initialAmount": 5000,
      "gatherAmountPerTrip": 10,
      "gatherDurationSeconds": 1.5,
      "maxGatherers": 3,
      "footprintWidth": 2,
      "footprintHeight": 2
    }
  ]
}
```

`initialAmount`는 **룰셋 기본값**이고, 맵의 `entities.json`이 `amount`로 인스턴스별 재정의합니다.

---

## 6. `tech.json` `[목표]`

현재 `TechTree.hpp`의 `UpgradeType`에는 `None` 센티넬만 있습니다.
검증기(`TechTreeValidator`)와 요구 구조는 준비되어 있으므로 데이터만 추가하면 됩니다.

```jsonc
{
  "upgrades": {
    "sharp_blades": {
      "displayName": "@tech.sharp_blades",
      "cost": { "gold": 100, "wood": 50 },
      "researchTimeTicks": 900,
      "researchedAt": ["barracks"],
      "requirements": { "buildings": ["barracks"], "upgrades": [] },
      "effects": [
        { "target": "warrior", "field": "attack.damage", "op": "add", "value": 3 }
      ]
    }
  }
}
```

`effects`는 **데이터로 표현된 스탯 수정**입니다. 코드에 업그레이드별 분기를 넣지 않기 위함입니다.
`op`는 `add` / `mul`(백분율 정수) / `set`만 허용합니다.

---

## 7. `animations.json`

스프라이트 클립과 유닛→스프라이트셋 매핑을 담습니다.

```jsonc
{
  "sprites": {
    "unit.warrior.blue.move": {
      "texturePath": "Factions/Knights/Troops/Warrior/Blue/Warrior_Blue.png",
      "frameWidth": 192, "frameHeight": 192,
      "row": 1, "frameCount": 6, "frameDurationSeconds": 0.1
    }
  },
  "unitSpriteSets": {
    "archer": "lancer"        // 유닛 id -> 스프라이트셋 이름
  }
}
```

### 키 규칙

```text
unit.<set>.<team색>.<action>      예: unit.warrior.blue.move
building.<id>.<team색>            예: building.barracks.red
resource.<id>.<단계>              예: resource.gold.3
effect.fire.<1~3>                 손상된 건물의 불. 작은 것부터 큰 것까지. anchor 는 불이 시작되는 바닥
world.tileset                     잔디 타일셋. 왼쪽 위 3x3 타일(64px)이 가장자리가 있는 잔디 덩어리여야 한다
world.water                       막힌 칸(blockedTiles)을 채우는 그림. 원래 크기로 반복된다
```

`Unit::spriteActionKey()`가 `move.wood` 같은 접미 키를 만들고,
`UnitViewModel`이 `unit.<set>.<team>.` 접두사를 붙여 조회합니다.

**`animations.json`은 시드를 대체합니다** (오버레이가 아님).
파일이 있으면 그것이 전부이고, 없으면 코드 시드를 씁니다.
다른 데이터 파일과 규칙이 다르므로 주의하십시오. `[현재]`

유닛을 추가하면 훈련 버튼의 그림 `command.train.<id>`를, 건물을 추가하면 건설 버튼의 그림 `command.build.<id>`를 함께 넣습니다.
없으면 버튼에 음표(`command.default`)가 나오므로 `--validate-data`가 실패로 알립니다.

### `strings/ko.json`

화면에 나오는 문구는 모두 여기에 있습니다. 명령이 거절된 이유(`refusal.*`), 명령 버튼의 이름과 설명 창(`command.*`, `tooltip.*`), 유닛 · 건물 · 자원의 이름, 지금 하는 일(`state.*`), HUD의 나머지(`hud.*`), 공격 경보(`alert.*`), 저장과 불러오기의 결과(`save.*`), 메뉴(`menu.*`), 일시정지(`pause.*`), 결과 화면(`result.*`), 로비(`lobby.*`)입니다. 게임 제목 `RTS`와 개발용 F3 화면만 코드에 있습니다.

```jsonc
{
  "strings": {
    "refusal.gold": "금이 {gold} 부족합니다",
    "refusal.missing_building": "{building}부터 지어야 합니다",
    "command.build": "건설",           // command.<명령>: 설명 창의 제목
    "command.build.about": "지을 건물을 고릅니다\nB 키는 ...",  // 그 아래의 설명. \n 으로 줄을 나눈다
    "tooltip.needs": "필요 건물: {building}",
    "unit.warrior": "전사",            // unit.<id>
    "building.barracks": "병영",       // building.<id>
    "state.gather": "채집 중",         // 선택 패널에서 이름 아래
    "hud.queue": "대기열 {count} / {capacity}"
  }
}
```

- `{gold}`, `{building}`, `{hp}`처럼 중괄호로 묶은 자리는 화면에 나올 때 채워집니다 `[code: fillIn]`. 뒤에 오는 조사는 받침과 상관없는 것(`부터`)을 씁니다.
- 설명 창은 줄을 저절로 나누지 않습니다. 한 줄은 한글 20자 안팎까지 들어갑니다(가장 좁은 화면에서 332px).
- 없는 키는 키 그대로 화면에 나옵니다. 유닛과 건물의 이름만 `displayName`(영어)으로 대신합니다. 유닛을 추가하면 `unit.<id>`와 `unit.<id>.about`, 건물을 추가하면 `building.<id>`와 `building.<id>.about`도 추가합니다. `.about`은 선택 패널에 나오는 한 줄 설명입니다. 유닛은 한글 30자, 생산 목록이 옆에 있는 건물은 18자 안팎까지 씁니다. 상성은 적지 않습니다. 코드가 배율표에서 계산합니다. `--validate-data`가 빠진 문구를 잡고, `rts_command_card`가 `src/`의 코드에 적힌 키를 모두 찾아 문구가 있는지 봅니다.
- 명령 버튼의 이름은 한글 여섯 자까지 들어갑니다.
- 시뮬레이션은 이 파일을 읽지 않습니다. 바꿔도 결정론과 상관없습니다.

### `maps.json`

로비의 맵 고르기에 나오는 맵과 그 차례입니다 `[code: loadMapList]`. 고른 적이 없으면 첫째가 골라져 있습니다.

```jsonc
{
  "maps": [
    { "id": "canyon", "file": "maps/portfolio.tmx" }   // file 은 data/ 에서 본 경로
  ]
}
```

- 이름은 `map.<id>`, 한 줄 설명은 `map.<id>.about`으로 `strings/ko.json`에 적습니다.
- 인원과 그림은 맵 파일에서 뽑으므로 적지 않습니다.
- `id`가 없거나 겹치는 것, 파일이 없는 것은 목록에서 빠지고 `--validate-data`가 실패로 알립니다.
- `id`는 플레이어의 설정 파일에 남으므로 바꾸지 않습니다. 바꾸면 지난번에 고른 맵을 잊습니다.

---

## 8. AI 프로필 `[목표]`

```jsonc
// data/ai/standard.json
{
  "id": "standard",
  "workerTarget": 12,
  "productionBuildings": ["barracks"],
  "dropOffBuildings": ["town_hall"],
  "armyComposition": { "warrior": 3, "archer": 2 },
  "waveSize": [4, 6, 8, 12],
  "waveIntervalTicks": 2700,
  "expandAtWorkers": 16
}
```

난이도는 **이 값의 차이로만** 표현합니다. AI 로직을 난이도별로 분기하지 않습니다.
현재 `AiBuildOrderState`가 `barracks`를 코드로 아는 문제가 여기서 해소됩니다.

---

## 9. 검증

로더는 다음을 검사하고, 실패한 엔트리를 **건너뛰지 않고 에러로 보고**합니다.

```text
[ ] id 형식: ^[a-z][a-z0-9_]*$
[ ] id 중복 없음
[ ] 참조 무결성: produces / requirements / researchedAt 의 id가 전부 존재
[ ] 순환 참조 없음 (requirements 그래프)
[ ] 수치 범위: 음수 금지, maxHp > 0, footprint >= 1
[ ] enum 문자열이 알려진 값인가
[ ] [목표] components 목록의 각 항목이 알려진 컴포넌트인가
[ ] [목표] 능력별 필드가 해당 컴포넌트 없이 존재하지 않는가
      (attack.* 가 있는데 components에 "attack"이 없으면 제작자의 실수다)
```

마지막 항목이 실수를 가장 많이 잡아줍니다.

---

## 10. 데이터를 바꿀 때

```text
1. JSON만 고친다. 코드 상수를 고치지 않는다.
2. 게임을 재시작하면 반영된다 (핫 리로드는 없음).
3. 밸런스 변경은 worldHash를 바꾼다.
   골든 해시를 함께 갱신하고 커밋 메시지에 "밸런스 변경"임을 명시한다.
   -> 리팩터링 커밋(해시 동일)과 구분하는 방법이다.  [03](03-DETERMINISM.md) D4
4. 스키마를 바꾸면 이 문서를 같은 커밋에서 고친다.
```

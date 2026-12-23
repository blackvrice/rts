# `.rtsmap` Package Format Spec v1

> 이 문서는 RTS 프로그램이 "맵을 읽어 게임을 구성하는 엔진"으로 동작하기 위한 **맵 패키지 포맷**을 정의합니다.
> 로더(`core/map`)와 맵 에디터는 **이 문서 하나**를 공통 계약으로 구현합니다.
>
> 관련 문서: [`ENGINE_ROADMAP.md`](ENGINE_ROADMAP.md) · [`ARCHITECTURE.md`](ARCHITECTURE.md)

---

## 0. 설계 원칙

```text
1. 맵 하나 = 파일 하나. 워크샵에서 받은 .rtsmap 단일 파일로 즉시 플레이된다.
2. 맵이 정의하고, 엔진은 해석만 한다. 승패·시작자원·유닛구성·지형·이벤트는 전부 맵 안에 있다.
3. 시뮬레이션에 영향을 주는 값은 전부 정수다. 부동소수는 맵 파일의 시뮬레이션 영역에 들어갈 수 없다.
4. 패키지는 콘텐츠 해시로 식별된다. 리플레이/세이브는 경로가 아니라 해시를 기록한다.
5. 알 수 없는 키는 무시하고 로드한다(forward compatible). 알 수 없는 *필수* 기능은 거부한다.
```

원칙 3이 중요한 이유: 현재 `MapData.tileSize`가 `float`이고 스폰 좌표가 `Vector2D(float)`입니다.
워크샵 맵이 `tileSize: 64.1` 같은 값을 넣는 순간 `worldHash` 재현성이 기기별로 깨집니다.
v1 포맷은 **타일 좌표 + 서브타일 정수 오프셋**만 허용합니다.

---

## 1. 컨테이너

`.rtsmap` = **ZIP(deflate, 암호화 없음)**. 확장자만 다릅니다.

```text
mymap.rtsmap
├─ map.json              필수. 매니페스트.
├─ terrain.bin           필수. 타일 레이어 바이너리.
├─ entities.json         필수. 시작 배치 엔티티.
├─ regions.json          선택. 트리거가 참조하는 명명 영역.
├─ data/                 선택. 이 맵 전용 룰셋 오버레이.
│   ├─ units.json
│   ├─ buildings.json
│   ├─ resources.json
│   └─ tech.json
├─ scripts/              선택. Lua 트리거.
│   ├─ main.lua
│   └─ *.lua
├─ locale/               선택. 문자열 테이블.
│   ├─ ko.json
│   └─ en.json
├─ tilesets/             선택. 맵 전용 타일셋 정의.
│   └─ grassland.json
├─ assets/               선택. 맵 전용 이미지/사운드.
└─ preview.png           선택. 워크샵 썸네일 (권장 512×512, ≤ 512 KB).
```

ZIP을 고른 이유: 에디터가 부분 갱신(지형만 저장)을 할 수 있고, 워크샵 업로드가 단일 파일이며,
miniz(단일 헤더, ~5 KLOC)만 `external/`에 추가하면 됩니다. `tmxlite`처럼 vendoring합니다.

### 1.1 로드 순서

```text
1. ZIP 열기 → map.json 파싱 → formatVersion / engineMin 검사
2. ruleset.base 로드 (엔진 기본 룰셋) → data/*.json 오버레이 적용
3. tilesets 해석 → terrain.bin 디코드 → TileMapSoA 채우기
4. entities.json 배치 (타입 id는 2단계 룰셋에서 해석)
5. regions.json 등록
6. scripts/ 로드 → Lua VM 생성 → main.lua 실행 (등록만, 실행은 틱에서)
7. contentHash 계산 → SessionContext에 기록
```

로드 실패 정책: **2~5단계의 실패는 하드 에러**(맵 거부, 사유를 UI에 표시)입니다.
현재 `loadMap()`이 실패 시 `defaultMapData()`로 조용히 대체하는 동작은 워크샵 맵에서는 위험합니다 —
플레이어가 "다른 맵이 켜진 걸" 모른 채 플레이하게 됩니다. 폴백은 내장 맵에만 허용합니다.

---

## 2. `map.json` — 매니페스트

```jsonc
{
  "format": "rtsmap",
  "formatVersion": 1,
  "engineMin": "0.9.0",

  "identity": {
    "uuid": "8f14e45f-ceea-467a-9c0f-1b2d3e4f5a6b",  // 최초 생성 시 1회 발급, 이후 불변
    "revision": 7,                                    // 저장할 때마다 +1
    "workshopId": null                                // 업로드 후 Steam이 채움
  },

  "meta": {
    "name": "@map.name",            // '@'로 시작하면 locale 키 참조
    "description": "@map.desc",
    "author": "sliveriver",
    "tags": ["skirmish", "2p", "melee"],
    "recommendedPlayers": 2
  },

  "world": {
    "width": 128,                   // 논리 타일 수
    "height": 128,
    "logicTilePixels": 16,          // 길찾기/충돌 격자 (정수, 2의 거듭제곱)
    "visualTilePixels": 64,         // 아트 타일 (현재 kVisualTilePixels 대응)
    "defaultTerrain": "grass",
    "tilesets": ["tilesets/grassland.json"]
  },

  "ruleset": {
    "base": "core",                 // 엔진 내장 룰셋 id (data/rulesets/core)
    "overlay": ["data/units.json", "data/buildings.json", "data/tech.json"],
    "mode": "merge"                 // "merge" = 기본값 위에 덮어쓰기, "replace" = 맵이 전부 정의
  },

  "players": [
    {
      "slot": 0,
      "controller": "human",        // human | ai | closed | open
      "team": 1,
      "faction": "kingdom",
      "color": "blue",
      "startResources": { "gold": 500, "wood": 300 },
      "supplyCap": 200,
      "startCameraTile": [16, 18],
      "aiProfile": null
    },
    {
      "slot": 1,
      "controller": "ai",
      "team": 2,
      "faction": "kingdom",
      "color": "red",
      "startResources": { "gold": 500, "wood": 300 },
      "supplyCap": 200,
      "startCameraTile": [110, 108],
      "aiProfile": "ai/standard"
    }
  ],
  "alliances": [[1], [2]],          // 팀 번호 그룹. 같은 배열 = 동맹.

  "fog": { "enabled": true, "explored": false },

  "victory": {
    "preset": "annihilation",       // 내장 프리셋 (아래 3.3)
    "script": null                  // 지정 시 preset 무시, 스크립트가 승패를 소유
  },

  "scripts": {
    "entry": "scripts/main.lua",
    "budget": { "instructionsPerTick": 200000, "memoryKb": 8192 }
  },

  "content": {
    "terrain": "terrain.bin",
    "entities": "entities.json",
    "regions": "regions.json"
  }
}
```

### 2.1 필드 규칙

| 규칙 | 내용 |
|---|---|
| **정수 전용** | `world`, `players.startResources`, 모든 타일 좌표는 정수. 실수 발견 시 로드 거부. |
| **문자열 id** | `faction`, `aiProfile`, 타입 id는 전부 문자열. enum 인덱스를 파일에 쓰지 않는다. |
| **locale 참조** | 문자열 값이 `@`로 시작하면 `locale/<lang>.json`의 키로 해석. 없으면 `en` → 키 자체 순으로 폴백. |
| **슬롯** | `players[i].slot`은 0부터 연속. `maxPlayers`는 배열 길이로 유도하므로 별도 필드 없음. |
| **팀 번호** | 1부터. 0은 중립(Neutral) 예약, `-1`은 적대적 중립 예약. |

### 2.2 현행 코드와의 매핑

| 현행 | v1 포맷 |
|---|---|
| `MapData.playerGold/playerWood/enemyGold/enemyWood` | `players[].startResources` (플레이어 수 제한 없음) |
| `MapData.tileSize (float 64)` | `world.logicTilePixels` + `world.visualTilePixels` (정수 분리) |
| `MapData.blockedTiles` | `terrain.bin`의 `flags` 레이어 비트 0 |
| 하드코딩된 `checkVictoryDefeat()` | `victory.preset` 또는 `victory.script` |
| `m_lastResourceLog[3]` (팀 3개 고정) | 슬롯 수 기반 동적 할당 |

---

## 3. 게임 규칙을 맵이 소유하는 방식

### 3.1 룰셋 오버레이

엔진은 `data/rulesets/core/`에 **기본 룰셋**을 둡니다(현재 `data/units.json` 등이 여기로 이동).
맵의 `data/*.json`은 그 위에 **부분 덮어쓰기**됩니다. 이게 요구사항 1의 "Unit Setting"입니다.

```jsonc
// mymap.rtsmap 안의 data/units.json — 이 맵에서만 궁수가 강해진다
{
  "archer": { "damage": 14, "range": 7 },
  "worker": { "moveSpeed": 90 }
}
```

`mode: "replace"`면 기본 룰셋을 무시하고 맵이 전체 유닛 목록을 정의합니다.
이 경우 맵은 스프라이트까지 제공해야 하므로 `assets/`와 `animations.json`이 필요합니다.

> **전제 조건:** `UnitType`/`BuildingType`/`ResourceType`이 C++ enum인 한 `replace` 모드도,
> 맵이 새 유닛을 추가하는 것도 불가능합니다. 로드맵 Phase 1(타입 id 전환)이 선행되어야 합니다.

### 3.2 `entities.json` — 배치와 인스턴스 속성

```jsonc
{
  "entities": [
    {
      "type": "town_hall",
      "owner": 0,                    // player slot, 중립은 -1
      "tile": [16, 18],
      "hpPercent": 100,
      "tag": "player_main_base",     // 트리거가 참조하는 이름표
      "props": { "rallyTile": [18, 21] }
    },
    {
      "type": "worker",
      "owner": 0,
      "tile": [18, 20],
      "count": 5,                    // 같은 유닛 n기를 주변에 퍼뜨려 배치
      "facing": 4,                   // 0~7, 8방향
      "tag": "starting_workers"
    },
    {
      "type": "gold",
      "owner": -1,
      "tile": [24, 20],
      "amount": 1500                 // 자원 노드 잔량 (요구사항 1의 Resource)
    }
  ]
}
```

| 필드 | 의미 |
|---|---|
| `type` | 룰셋에서 해석되는 문자열 id. 미해석 시 로드 거부. |
| `owner` | 플레이어 슬롯. `-1` = 중립. |
| `tile` | 타일 좌표(정수). 건물은 footprint 좌상단, 유닛은 타일 중심에 스폰. |
| `subtile` | 선택. `[dx, dy]`, `logicTilePixels` 내의 정수 오프셋. 유닛 미세 배치용. |
| `hpPercent` | 1~100. 시나리오에서 "반파된 건물" 표현. |
| `amount` | 자원 노드 전용. 없으면 룰셋 기본값. |
| `tag` | 선택. 트리거에서 `rts.units.byTag("...")`로 조회. 중복 허용(그룹이 됨). |
| `count` | 선택. 동일 엔티티 반복 배치. 배치 순서는 결정적(나선형 탐색). |
| `props` | 타입별 추가 속성. 엔진이 모르는 키는 무시. |

**배치 순서가 곧 EntityId 순서**입니다. 배열 순서를 로더가 그대로 따르므로 같은 맵은 항상 같은 초기 `worldHash`를 만듭니다.

### 3.3 승패 — 프리셋과 스크립트

내장 프리셋(엔진 제공, 맵이 스크립트를 안 써도 되게):

| preset | 조건 |
|---|---|
| `annihilation` | 한 팀의 모든 건물+유닛 소멸 시 패배 |
| `structures` | 한 팀의 모든 **건물** 소멸 시 패배 (현재 동작에 가장 가까움) |
| `main_building` | `tag`가 `main_building`인 건물 전멸 시 패배 |
| `script` | 스크립트가 `rts.game.win/lose`를 직접 호출 |

지금 하드코딩된 "TownHall 파괴 = 패배"는 `structures` 프리셋의 특수 케이스로 흡수합니다.
프리셋 자체도 엔진 내부의 Lua로 구현하면 코드 경로가 하나가 되어 유지가 쉽습니다.

---

## 4. `terrain.bin` — 지형 레이어

타일 레이어는 128×128 = 16K 타일 × 여러 레이어입니다. JSON으로 쓰면 수 MB가 되고
파싱이 느려지므로 바이너리로 둡니다.

```text
오프셋  크기   내용
0       4      매직 "RTST"
4       2      version (= 1, little-endian)
6       2      layerCount
8       4      width
12      4      height
16      ...    레이어 디스크립터 × layerCount
               { u8 kind, u8 elemBytes, u8 compression, u8 reserved, u32 byteLength }
...     ...    레이어 페이로드 (디스크립터 순서대로 연속)
```

| kind | 이름 | elemBytes | 의미 |
|---|---|---|---|
| 0 | `terrain` | 2 | 타일셋의 타일 인덱스. 렌더링 + `TileStaticData` 조회. |
| 1 | `moveCost` | 1 | A* 이동 비용. `0` = 통행 불가, `1` = 기본. |
| 2 | `flags` | 1 | 비트: 0 `blocked`, 1 `unbuildable`, 2 `blocksVision`, 3 `water`, 4 `ramp`, 5~7 예약 |
| 3 | `height` | 1 | 고도(시야/사거리 보너스용). v1에서는 렌더링만. |
| 4 | `decor` | 2 | 선택. 지형 위 장식 타일(게임 로직 무관). |

`compression`: `0` = raw, `1` = RLE(u16 run + 값), `2` = zlib(miniz).
에디터는 기본 `1`(RLE)로 저장합니다 — 대부분의 맵은 같은 타일이 길게 이어지므로 압축률이 좋고 디코드가 빠릅니다.

이 구조는 기존 `TileMapSoA{terrain, moveCost, flags, heightMap}`와 1:1로 대응하므로
디코더는 `TileMapSoA::init()` 후 `memcpy` 수준입니다. 현재 `TileMapSoA`는 선언만 있고
맵 로더가 채우지 않는데, 이 레이어가 그 구멍을 메웁니다.

### 4.1 타일셋 정의

```jsonc
// tilesets/grassland.json
{
  "id": "grassland",
  "texture": "assets/tilesets/grassland.png",   // 맵 내부 또는 "core:" 접두사로 엔진 에셋
  "tilePixels": 64,
  "columns": 16,
  "tiles": {
    "0": { "name": "grass",  "moveCost": 1, "buildable": true  },
    "1": { "name": "water",  "moveCost": 0, "buildable": false, "flags": ["blocked", "water"] },
    "2": { "name": "cliff",  "moveCost": 0, "buildable": false, "flags": ["blocked", "blocksVision"] },
    "3": { "name": "forest", "moveCost": 2, "buildable": false, "flags": ["blocksVision"] }
  }
}
```

타일셋이 `moveCost`/`flags` 기본값을 주고, `terrain.bin`의 해당 레이어가 **명시적으로 덮어쓸 수 있습니다**.
에디터는 타일을 칠할 때 타일셋 기본값을 자동 기입하고, 사용자가 개별 타일을 수동 조정할 수 있게 합니다.

> 현재 `core/data/TileStaticData.hpp`는 정의되지 않은 `ResourceId`를 참조하는 미사용 스텁입니다.
> 이 스펙에 맞춰 다시 작성하는 것이 Phase 2의 첫 작업입니다.

### 4.2 `regions.json`

```jsonc
{
  "regions": [
    { "name": "player_base",  "rect": [10, 12, 24, 26] },   // [x1,y1,x2,y2] 타일 포함 범위
    { "name": "choke_north",  "rect": [60, 20, 68, 26] }
  ]
}
```

SC 트리거 에디터의 "Location"에 해당합니다. 트리거가 `rts.region("choke_north")`로 참조합니다.
v1은 직사각형만 지원합니다(판정이 정수 비교라 결정론에 안전).

---

## 5. 콘텐츠 해시와 버전

```text
contentHash = SHA-256( canonical(map.json) || terrain.bin || canonical(entities.json)
                       || canonical(regions.json) || 각 data/*.json || 각 scripts/*.lua )
```

- `canonical()`: 키 정렬 + 공백 제거한 JSON 직렬화. 에디터가 키 순서를 바꿔도 해시가 안 흔들립니다.
- `assets/`, `preview.png`, `locale/`은 **해시에서 제외**합니다. 썸네일을 바꿔도 리플레이가 깨지면 안 됩니다.
- 리플레이/세이브는 `mapPath` 대신 `{ uuid, revision, contentHash }`를 기록합니다.
  재생 시 해시가 다르면 "맵이 수정되었습니다 — 재생 결과가 다를 수 있습니다"를 경고하고 계속할지 묻습니다.

현재 `ReplayLog`가 `mapPath` 문자열만 저장하고 시작 월드는 `tiled_skirmish.tmx`에 강하게 묶여 있다고
`DEVELOPMENT_PLAN.md` 2.2가 지적한 문제가 여기서 정리됩니다.

---

## 6. 검증 (로더가 거부해야 하는 것)

워크샵 맵은 신뢰할 수 없는 입력입니다. 로더는 다음을 **로드 전에** 검사합니다.

```text
구조:
- formatVersion > 지원 버전 → 거부 ("더 최신 버전의 게임이 필요합니다")
- width/height 범위 (8 ~ 512), width*height ≤ 262144
- ZIP 엔트리 수 ≤ 4096, 압축 해제 총량 ≤ 256 MB (zip bomb 방어)
- 경로에 "..", 절대 경로, 심볼릭 링크 포함 시 거부

값:
- 시뮬레이션 필드에 실수/NaN/음수 → 거부
- 알 수 없는 타입 id → 거부 (어느 엔트리인지 명시)
- 엔티티가 맵 밖 / 건물 footprint가 blocked 타일과 겹침 → 거부
- players[].slot 중복/불연속, team 미지정 → 거부

스크립트:
- scripts/ 총 바이트 ≤ 2 MB
- Lua 바이트코드(0x1B "Lua" 헤더) → 거부, 소스만 허용 (바이트코드 VM 익스플로잇 방어)

에셋:
- 이미지 ≤ 4096×4096, 파일당 ≤ 16 MB, 총 ≤ 128 MB
- 허용 확장자 화이트리스트 (.png .ogg .wav .json .lua)
```

`scripts/gen_portfolio_map.py`가 이미 "blocked 타일 대비 엔티티/footprint 배치 검증"을 하고 있습니다 —
그 로직을 C++ 검증기로 옮기면 에디터·로더·CI가 같은 규칙을 공유합니다.

---

## 7. 마이그레이션

기존 `data/maps/*.json`과 `*.tmx`는 버리지 않습니다.

```text
1. MapLoader는 확장자로 계속 분기: .rtsmap | .json | .tmx
2. .json/.tmx 경로는 "레거시 임포터"로 강등 — 읽어서 MapPackage 메모리 표현으로 변환
3. 에디터에 "Import .tmx" 제공 → .rtsmap으로 저장
4. portfolio.tmx / tiled_skirmish.tmx는 .rtsmap으로 변환해 내장 맵으로 재배포
5. 레거시 경로는 CTest에 남겨 회귀 방지, 단 신규 기능(트리거/다중 슬롯)은 지원하지 않음
```

`rts_headless_smoke`는 `portfolio.tmx` 90틱 실행을 검사하고 있으므로,
변환 후 **같은 초기 `worldHash`가 나오는지**를 마이그레이션 합격 기준으로 씁니다.

---

## 8. 미결 사항

| 항목 | 메모 |
|---|---|
| 맵 전용 애니메이션 | `mode: "replace"` 룰셋이 새 유닛을 정의할 때 스프라이트 시트 규약 필요. Phase 5로 미룸. |
| 고도(`height`) 게임플레이 | v1은 렌더링 전용. 사거리/시야 보너스는 결정론 검증 후 도입. |
| 다각형 region | v1은 rect만. 필요해지면 타일 비트마스크 레이어로 확장. |
| 맵 전용 사운드 | `assets/` 허용은 해두되 로더 연결은 Phase 5. |

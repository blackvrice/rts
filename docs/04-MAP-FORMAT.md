# 04. 맵 패키지 포맷 `.rtsmap` v1

> **규범 문서.** 맵 로더(`core/map`)와 맵 에디터([07](07-EDITOR.md))는 이 문서 하나를 공통 계약으로 구현합니다.
> 상태: **계획** — 현재 코드는 레거시 `.json` / `.tmx`만 읽습니다. 그 형식의 땅과 부속품은 9장.

포맷 선택의 근거는 [ADR-0001](adr/0001-map-package-format.md)에 있습니다.

---

## 0. 설계 원칙

```text
1. 맵 하나 = 파일 하나. 워크샵에서 받은 .rtsmap 단일 파일로 즉시 플레이된다.
2. 맵이 정의하고 엔진은 해석만 한다. 승패·시작자원·유닛구성·지형·이벤트가 전부 맵 안에 있다.
3. 시뮬레이션에 영향을 주는 값은 전부 정수다.
4. 패키지는 콘텐츠 해시로 식별된다. 리플레이/세이브는 경로가 아니라 해시를 기록한다.
5. 알 수 없는 키는 무시하고 로드한다(forward compatible).
   알 수 없는 *필수* 기능은 거부한다.
```

원칙 3이 중요한 이유: 현재 `MapData::tileSize`가 `float`이고 스폰 좌표가 `Vector2D(float)`입니다.
워크샵 맵이 `tileSize: 64.1` 같은 값을 넣는 순간 기기별 재현성이 깨집니다([03](03-DETERMINISM.md) 4.6).
v1은 **타일 좌표 + 서브타일 정수 오프셋**만 허용합니다.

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
│   ├─ units.json  buildings.json  resources.json  tech.json
├─ scripts/              선택. Lua 트리거.
│   └─ main.lua  *.lua
├─ locale/               선택. 문자열 테이블.
│   └─ ko.json  en.json
├─ tilesets/             선택. 맵 전용 타일셋 정의.
├─ assets/               선택. 맵 전용 이미지/사운드.
└─ preview.png           선택. 워크샵 썸네일 (권장 512×512, ≤ 512 KB).
```

ZIP을 고른 이유: 에디터가 부분 갱신(지형만 저장)을 할 수 있고, 워크샵 업로드가 단일 파일이며,
miniz(단일 헤더)만 `external/`에 추가하면 됩니다. `tmxlite`처럼 vendoring합니다.

### 1.1 로드 순서

```text
1. ZIP 열기 -> map.json 파싱 -> formatVersion / engineMin 검사
2. ruleset.base 로드 (엔진 기본 룰셋) -> data/*.json 오버레이 적용
3. tilesets 해석 -> terrain.bin 디코드 -> TileMapSoA 채우기
4. entities.json 배치 (타입 id는 2단계 룰셋에서 해석)
5. regions.json 등록
6. scripts/ 로드 -> Lua VM 생성 -> main.lua 실행 (등록만, 실행은 틱에서)
7. contentHash 계산 -> SessionContext에 기록
```

**로드 실패 정책: 2~5단계의 실패는 하드 에러**입니다. 맵을 거부하고 사유를 UI에 표시합니다.

현재 `loadMap()`이 실패 시 `defaultMapData()`로 조용히 대체하는 동작은 워크샵 맵에서 위험합니다 —
플레이어가 "다른 맵이 켜진 걸" 모른 채 플레이하게 됩니다. **폴백은 내장 맵에만 허용합니다.**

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
    "visualTilePixels": 64,         // 아트 타일
    "defaultTerrain": "grass",
    "tilesets": ["tilesets/grassland.json"]
  },

  "ruleset": {
    "base": "core",                 // 엔진 내장 룰셋 id (data/rulesets/core)
    "overlay": ["data/units.json", "data/buildings.json", "data/tech.json"],
    "mode": "merge"                 // "merge" = 기본값 위에 덮어쓰기, "replace" = 맵이 전부 정의
  },

  "players": [
    { "slot": 0, "controller": "human", "team": 1, "race": "human", "color": "blue",
      "startResources": { "gold": 500, "mana": 100 }, "supplyCap": 200,
      "startCameraTile": [16, 18], "aiProfile": null },
    { "slot": 1, "controller": "ai", "team": 2, "race": "human", "color": "red",
      "startResources": { "gold": 500, "mana": 100 }, "supplyCap": 200,
      "startCameraTile": [110, 108], "aiProfile": "ai/standard" }
  ],
  "alliances": [[1], [2]],          // 팀 번호 그룹. 같은 배열 = 동맹.

  "fog": { "enabled": true, "explored": false },

  "victory": {
    "preset": "annihilation",       // 내장 프리셋 (3.3절)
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
| **정수 전용** | `world`, `startResources`, 모든 타일 좌표는 정수. 실수 발견 시 로드 거부. |
| **문자열 id** | `race`, `aiProfile`, 타입 id는 전부 문자열. enum 인덱스를 파일에 쓰지 않는다. |
| **종족** | 본진과 일꾼은 id 대신 `"start_role": "main_building"`, `"worker"`로 적는다. 참가자의 종족이 자기 것을 세운다([ADR-0024](adr/0024-recruits-become-other-soldiers.md)). 옛 맵의 `town_hall`과 `worker`도 같은 뜻으로 읽는다. 다른 id는 `races.json`의 `standIns`로 바꾼다. 지금의 JSON 맵은 `type` 자리에, Tiled 맵은 `kind` 자리에 `start_role`을 쓴다. `race`는 맵이 종족을 정해야 할 때만 적는 계획이고, 지금은 로비에서 고른다. |
| **locale 참조** | 값이 `@`로 시작하면 `locale/<lang>.json`의 키로 해석. 없으면 `en` → 키 자체 순으로 폴백. |
| **슬롯** | `slot`은 0부터 연속. `maxPlayers`는 배열 길이로 유도하므로 별도 필드 없음. |
| **팀 번호** | 1부터. `0`은 중립(Neutral) 예약, `-1`은 적대적 중립 예약. |

### 2.2 현행 코드와의 매핑

| 현행 | v1 포맷 |
|---|---|
| `MapData::playerGold/playerMana/enemyGold/enemyMana` | `players[].startResources` (인원 제한 없음) |
| `MapData::tileSize` (float 64) | `world.logicTilePixels` + `world.visualTilePixels` (정수 분리) |
| `MapData::blockedTiles` | `terrain.bin`의 `flags` 레이어 비트 0 |
| 하드코딩 `checkVictoryDefeat()` | `victory.preset` 또는 `victory.script` |
| `m_lastResourceLog[3]` (팀 3개 고정) | 슬롯 수 기반 동적 할당 |

---

## 3. 게임 규칙을 맵이 소유하는 방식

### 3.1 룰셋 오버레이

엔진은 `data/rulesets/core/`에 **기본 룰셋**을 둡니다(현재 `data/units.json` 등이 여기로 이동).
맵의 `data/*.json`은 그 위에 **부분 덮어쓰기**됩니다. 이것이 요구사항 1의 "Unit Setting"입니다.

```jsonc
// mymap.rtsmap 안의 data/units.json — 이 맵에서만 궁수가 강해진다
{
  "archer": { "attackDamage": 14, "attackRange": 7 },
  "worker": { "moveSpeed": 90 }
}
```

`mode: "replace"`면 기본 룰셋을 무시하고 맵이 전체 목록을 정의합니다.
이 경우 맵은 스프라이트까지 제공해야 하므로 `assets/`와 애니메이션 정의가 필요합니다.

> **전제 조건:** 유닛과 건물은 문자열 id로만 다루므로 새로 추가할 수 있습니다(2026-12-26).
> `ResourceType`은 아직 C++ enum이라 새 자원, 그리고 `replace` 모드는 안 됩니다.
> [12. 로드맵](12-ROADMAP.md) Phase 1의 나머지가 선행되어야 합니다.

스키마 상세는 [06. 데이터 스키마](06-DATA-SCHEMA.md).

### 3.2 `entities.json` — 배치와 인스턴스 속성

```jsonc
{
  "entities": [
    { "start_role": "main_building", "owner": 0, "tile": [16, 18], "hpPercent": 100,
      "tag": "player_main_base", "props": { "rallyTile": [18, 21] } },

    { "start_role": "worker", "owner": 0, "tile": [18, 20],
      "count": 5, "facing": 4, "tag": "starting_workers" },

    { "type": "gold", "owner": -1, "tile": [24, 20], "amount": 1500 }
  ]
}
```

| 필드 | 의미 |
|---|---|
| `type` | 룰셋에서 해석되는 문자열 id. 미해석 시 로드 거부. |
| `start_role` | `type` 대신. `main_building` 또는 `worker`. 주인의 종족이 자기 본진이나 일꾼을 세운다. |
| `owner` | 플레이어 슬롯. `-1` = 중립. |
| `tile` | 타일 좌표(정수). 건물은 footprint 좌상단, 유닛은 타일 중심에 스폰. |
| `subtile` | 선택. `[dx, dy]`, `logicTilePixels` 내의 정수 오프셋. 유닛 미세 배치용. |
| `hpPercent` | 1~100. 시나리오에서 "반파된 건물" 표현. |
| `amount` | 자원 노드 전용. 없으면 룰셋 기본값. |
| `tag` | 선택. 트리거에서 `rts.units.byTag("...")`로 조회. 중복 허용(그룹이 됨). |
| `count` | 선택. 동일 엔티티 반복 배치. 배치 순서는 결정적(나선형 탐색). |
| `facing` | 0~7, 8방향. |
| `props` | 타입별 추가 속성. 엔진이 모르는 키는 무시. |

**배열 순서가 곧 EntityId 순서**입니다. 로더가 배열 순서를 그대로 따르므로
같은 맵은 항상 같은 초기 `worldHash`를 만듭니다.

### 3.3 승패 — 프리셋과 스크립트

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

128×128 = 16K 타일 × 여러 레이어입니다. JSON으로 쓰면 수 MB가 되고 파싱이 느리므로 바이너리로 둡니다.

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
| 0 | `terrain` | 2 | 타일셋의 타일 인덱스. 렌더링 + 타일 속성 조회. |
| 1 | `moveCost` | 1 | A* 이동 비용. `0` = 통행 불가, `1` = 기본. |
| 2 | `flags` | 1 | 비트 0 `blocked`, 1 `unbuildable`, 2 `blocksVision`, 3 `water`, 4 `ramp`, 5~7 예약 |
| 3 | `height` | 1 | 고도. v1에서는 렌더링만. |
| 4 | `decor` | 2 | 선택. 지형 위 장식 타일(게임 로직 무관). |

`compression`: `0` = raw, `1` = RLE(u16 run + 값), `2` = zlib(miniz).
에디터는 기본 `1`(RLE)로 저장합니다 — 대부분의 맵은 같은 타일이 길게 이어집니다.

이 구조는 기존 `TileMapSoA{terrain, moveCost, flags, heightMap}`와 1:1 대응이므로
디코더는 `init()` 후 `memcpy` 수준입니다. 현재 `TileMapSoA`는 선언만 있고 로더가 채우지 않는데,
이 레이어가 그 구멍을 메웁니다.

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

타일셋이 기본값을 주고, `terrain.bin`의 레이어가 **명시적으로 덮어쓸 수 있습니다**.
에디터는 타일을 칠할 때 타일셋 기본값을 자동 기입하고, 사용자가 개별 타일을 수동 조정할 수 있게 합니다.

> `core/data/TileStaticData.hpp`는 현재 정의되지 않은 `ResourceId`를 참조하는 미사용 스텁입니다.
> 이 스펙에 맞춰 다시 작성하는 것이 Phase 2의 첫 작업입니다.

### 4.2 `regions.json`

```jsonc
{
  "regions": [
    { "name": "player_base", "rect": [10, 12, 24, 26] },   // [x1,y1,x2,y2] 타일 포함 범위
    { "name": "choke_north", "rect": [60, 20, 68, 26] }
  ]
}
```

스타크래프트 트리거 에디터의 "Location"에 해당합니다. 트리거가 `rts.region("choke_north")`로 참조합니다.
v1은 직사각형만 지원합니다 — 판정이 정수 비교라 결정론에 안전합니다.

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

---

## 6. 검증 — 로더가 거부해야 하는 것

워크샵 맵은 신뢰할 수 없는 입력입니다. 로더는 다음을 **로드 전에** 검사합니다.

```text
구조:
- formatVersion > 지원 버전 -> 거부 ("더 최신 버전의 게임이 필요합니다")
- width/height 범위 (8 ~ 512), width*height <= 262144
- ZIP 엔트리 수 <= 4096, 압축 해제 총량 <= 256 MB (zip bomb 방어)
- 경로에 "..", 절대 경로, 심볼릭 링크 포함 시 거부

값:
- 시뮬레이션 필드에 실수/NaN/음수 -> 거부
- 알 수 없는 타입 id -> 거부 (어느 엔트리인지 명시)
- 엔티티가 맵 밖 / 건물 footprint가 blocked 타일과 겹침 -> 거부
- players[].slot 중복/불연속, team 미지정 -> 거부

스크립트:
- scripts/ 총 바이트 <= 2 MB
- Lua 바이트코드(0x1B "Lua" 헤더) -> 거부, 소스만 허용

에셋:
- 이미지 <= 4096x4096, 파일당 <= 16 MB, 총 <= 128 MB
- 허용 확장자 화이트리스트 (.png .ogg .wav .json .lua)
```

`scripts/gen_portfolio_map.py`가 이미 "blocked 타일 대비 엔티티/footprint 배치 검증"을 하고 있습니다.
그 로직을 C++ 검증기로 옮기면 에디터·로더·CI가 같은 규칙을 공유합니다.

---

## 7. 마이그레이션

기존 `data/maps/*.json`과 `*.tmx`는 버리지 않습니다.

```text
1. MapLoader는 확장자로 계속 분기: .rtsmap | .json | .tmx
2. .json/.tmx 경로는 "레거시 임포터"로 강등 — 읽어서 MapPackage 메모리 표현으로 변환
3. 에디터에 "Import .tmx" 제공 -> .rtsmap으로 저장
4. portfolio.tmx / tiled_skirmish.tmx를 .rtsmap으로 변환해 내장 맵으로 재배포
5. 레거시 경로는 CTest에 남겨 회귀 방지. 단 신규 기능(트리거/다중 슬롯)은 지원하지 않음
```

`rts_headless_smoke`가 `portfolio.tmx` 90틱 실행을 검사하므로,
변환 후 **같은 초기 `worldHash`가 나오는지**를 마이그레이션 합격 기준으로 씁니다.

---

## 8. 미결 사항

| 항목 | 메모 |
|---|---|
| 맵 전용 애니메이션 | `replace` 룰셋이 새 유닛을 정의할 때의 스프라이트 규약. 후순위. |
| 고도 게임플레이 | v1은 렌더링 전용. 사거리/시야 보너스는 결정론 검증 후 도입. |
| 다각형 region | v1은 rect만. 필요해지면 타일 비트마스크 레이어로 확장. |
| 맵 전용 사운드 | `assets/` 허용은 해두되 로더 연결은 후순위. |

---

## 9. 지금 읽는 땅과 부속품 (`.tmx`와 `.json`)

> `.rtsmap`이 나오기 전까지의 형식입니다. 지금 게임이 읽습니다 `[code: MapLoader]`. 땅과 부속품의 목록은 `data/terrain.json`에 있습니다([06](06-DATA-SCHEMA.md)).

땅은 여덟 가지이고 한 맵에 섞을 수 있습니다. 두 땅이 만나는 곳의 들쭉날쭉한 가장자리와 물가는 게임이 그리므로, 맵에는 칸마다 어느 땅인지만 적습니다.

| id | 땅 | 막힌 칸의 액체 | 어울리는 종족 |
|---|---|---|---|
| `meadow` | 초원 | 호수 | 인간 |
| `rock` | 바위산 | 찬 호수 | 드워프 |
| `glade` | 요정 숲 | 빛나는 연못 | 요정족 |
| `swamp` | 늪 | 늪물 | 몬스터 |
| `grave` | 묘지 | 보랏빛 못 | 언데드 |
| `ember` | 화산 | 용암 | 마족 |
| `snow` | 설원 | 얼음물 | 중립 |
| `sand` | 사막 | 오아시스 | 중립 |

땅은 겉모습일 뿐이고 규칙을 바꾸지 않습니다. 부속품은 두 가지입니다. 나무나 바위처럼 **서 있는 것**은 발밑의 칸(`blocks`)을 막고, 꽃이나 자갈처럼 **깔린 것**은 유닛이 밟고 지나갑니다.

### 9.1 Tiled로 만들기

1. `data/maps/template.tmx`를 같은 폴더에 다른 이름으로 복사해 Tiled로 엽니다. 32px 칸 64×64개의 빈 초원에 두 사람의 시작 자리가 있습니다. 여덟 땅이 다 나오는 예는 `realms.tmx`입니다.
2. **땅:** 레이어 `ground`를 고르고 `ground` 타일셋에서 좋아하는 땅의 4×4칸을 끌어 잡아 칠합니다. 어느 칸을 써도 게임에서는 같습니다. 비워 둔 칸은 초원입니다.
3. **물과 용암:** 레이어 `collision`에 `collision` 타일을 칠합니다. 그 자리의 땅에 맞는 액체가 되고 아무도 지나지 못합니다.
4. **부속품:** 레이어 `decor`를 고르고 타일 넣기(단축키 T)로 `props` 타일셋의 그림을 놓습니다. X를 누르면 좌우가 뒤집힙니다. 크기를 바꾸거나 돌린 것은 게임에 나오지 않습니다.
5. **시작 자리와 금:** 레이어 `objects`의 점을 옮기거나 복사합니다.
6. `data/maps.json`에 한 줄, `data/strings/ko.json`에 `map.<id>`와 `map.<id>.about`을 넣으면 로비에 나옵니다. 그 전에 시험하려면 환경 변수 `RTS_MAP`에 파일의 경로를 적고 게임을 켭니다.

규칙:

- 땅은 타일의 `class`가 정하고, 이름이 `ground`인 타일 레이어만 읽습니다. 이름에 `collis`가 들어간 레이어는 막힌 칸입니다.
- 타일 오브젝트의 `class`(없으면 그 타일의 `class`)가 부속품의 id입니다. 자리는 그림 아래 변의 가운데입니다.
- 맵의 타일 번호는 타일셋 안의 차례입니다. `terrain.json`의 땅과 부속품은 **끝에만 더하고** 차례를 바꾸지 않습니다. 바꾸면 이미 만든 맵의 그림이 다른 것이 됩니다.
- 모르는 땅은 초원이 되고 모르는 부속품은 빠집니다. 둘 다 콘솔에 남습니다.

### 9.2 JSON

```jsonc
{
  "theme": "snow",                                                   // 맵 전체의 땅. 없으면 meadow
  "ground": [ { "theme": "ember", "x": 40, "y": 10, "w": 30, "h": 20 } ],  // 칸. 뒤의 것이 앞의 것을 덮는다
  "decor": [ { "prop": "snowy_pine", "x": 640, "y": 480, "flip": true } ], // 월드 좌표, 발밑의 가운데
  "levels": [ { "level": "high", "x": 0, "y": 0, "w": 40, "h": 60 },       // 칸. low, high, ramp. 뒤의 것이 앞의 것을 덮는다
              { "level": "ramp", "x": 36, "y": 40, "w": 8, "h": 12 } ]
}
```

### 9.3 읽은 뒤

- 서 있는 부속품이 막는 칸은 `MapData::blockedTiles`에 들어가므로 길찾기, 건설, AI가 벽과 똑같이 봅니다. 칸은 정수로만 셉니다.
- `MapData::scenery`(칸마다의 땅, 부속품, 부속품만이 막은 칸)는 그림에만 씁니다. `worldHash`와 세이브에 들어가지 않습니다.
- 게임 안의 에디터([07](07-EDITOR.md))도 `DataRegistry::themes()`와 `props()`를 팔레트로 쓰면 됩니다.

### 9.4 네 명이 하는 맵

- 주인은 `player`(1), `enemy`(2), `p3`, `p4`입니다. 시작 자원은 맵 속성 `playerGold`, `enemyGold`, `p3Gold`, `p4Gold`와 `...Mana`입니다.
- **참가자 1과 2는 마주 보는 자리, 1과 3은 이웃한 자리에 둡니다.** 로비의 1 대 1은 1과 2가 하고, 2 대 2는 1과 3, 2와 4가 한편입니다([ADR-0034](adr/0034-who-plays-is-an-alliance-per-place.md)).
- 90도 돌린 맵은 막힌 칸, 자원, 시작 자리가 모두 같아야 합니다. 서 있는 부속품이 막는 크기는 16px 단위로 적혀 있고 32px 칸으로 반올림됩니다. 3×1은 한 칸이라 그대로 돌려도 되고, 4×2는 두 칸이라 둘을 위아래로 겹쳐 정사각형으로 놓습니다.
- 건물과 자원은 돌지 않습니다(본진은 8×4칸, 금과 마정석은 4×2칸). 돌린 자리에서도 본진의 벽에서 더미의 벽까지가 일곱 칸이 되게 둡니다. `scripts/gen_realms_map.py`의 `beside`가 이 자리를 셉니다.
- 유닛의 몸은 지름이 두 칸 안팎입니다(32px 칸). 본진 입구는 9칸보다 좁게 하지 않습니다. 넷이 나란히 지납니다.
- 본진 둘레 20칸쯤은 비워 둡니다. AI는 28칸 안에서 자리를 찾고, 건물 사이에 세 칸을 비웁니다.

예는 `pinwheel.tmx`이고, `scripts/gen_pinwheel_map.py`가 위의 것을 확인한 뒤에만 씁니다.

### 9.5 언덕과 비탈길

- **Tiled:** 타일셋 `tilesets/height.tsx`를 맵에 더하고, 이름이 `height`인 타일 레이어에 `high`(2층)와 `ramp`(비탈길)를 칠합니다. 비운 칸은 낮은 땅입니다. 레이어의 불투명도를 낮추면 아래의 땅이 보입니다.
- **절벽은 칠하지 않습니다.** 높은 칸과 낮은 칸이 닿으면(모서리도) 양쪽 한 칸씩을 로더가 막습니다. 그래서 언덕에서 쓸 수 있는 땅은 칠한 것보다 한 칸 안쪽입니다.
- 비탈길은 절벽을 **안팎으로 두 칸 넘게** 가로질러야 합니다. 너비는 9칸보다 좁게 하지 않습니다. 양옆 한 칸은 절벽의 끝과 닿습니다.
- 가장자리가 한 칸씩 계단으로 내려가면 게임에서는 45도의 곧은 선으로 보입니다. 다른 기울기는 꺾인 선이 되니, 곧은 변과 45도만 씁니다. 물도 같습니다.
- 언덕 위의 물과 부속품은 낮은 땅에서처럼 놓습니다. 절벽의 두 칸에는 놓지 않습니다.
- 규칙은 [01](01-GAME-DESIGN.md) 6장, 까닭은 [ADR-0035](adr/0035-high-ground-is-a-level-per-cell.md)에 있습니다. 예는 `pinwheel.tmx`입니다.

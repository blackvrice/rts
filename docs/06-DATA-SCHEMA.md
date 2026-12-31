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
  races.json        종족마다 지을 수 있는 건물
  resources.json    자원 노드 스탯
  animations.json   스프라이트 클립 + 유닛→스프라이트셋 매핑
  strings/ko.json   화면 문구
  maps.json         로비에 나오는 맵의 목록
  terrain.json      땅의 종류와 부속품
  visual_scale.json 건물과 자원의 그림을 얼마나 크게 그리는가
  maps/*.json       레거시 시나리오
  maps/*.tmx        레거시 Tiled 맵

[목표]
data/
  rulesets/core/    엔진 기본 룰셋 (위 4개가 여기로 이동)
    units.json  buildings.json  races.json  resources.json  tech.json  animations.json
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
      "manaCost": 0,
      "foodCost": 1
    }
  ]
}
```

### 필드

| 필드 | 타입 | 기본 | 비고 |
|---|---|---|---|
| `id` | string | — | 필수. 소문자 + 언더스코어. 전역 고유. |
| `displayName` | string | 유닛의 `id` | HUD 표시명. `@` 접두사로 locale 참조 가능(목표). |
| `portrait` | string | `""` | 비면 제네릭 폴백 |
| `maxHp` | number | 100 | |
| `attackDamage` | number | 10 | |
| `attackRange` | number | 80 | 대상 몸의 가장자리까지. 건물 벽에는 `collisionRadius` + 16까지만 다가갈 수 있으므로, 건물을 공격하려면 `collisionRadius` + 18 이상이어야 한다 |
| `attackCooldown` | number | 0.8 | 초 |
| `moveSpeed` | number | 120 | |
| `armor` | number | 0 | 데미지에서 차감 |
| `sightRange` | number | 8 | 64px 기준 타일 수. 맵의 `tileSize`와 상관없다 |
| `acquisitionRange` | number | 320 | 명령 없이 싸울 적을 알아채는 거리(월드 단위). `attackRange`가 더 길면 그쪽을 쓴다 |
| `collisionRadius` | number | 28 | 충돌 원 반경 |
| `buildTimeSeconds` | number | 8 | 생산 소요 |
| `weaponType` | enum str | `normal` | [01](01-GAME-DESIGN.md) 상성표 |
| `attackLine` | enum str | 없음 | 어느 공격 연구를 받나: `melee`, `ranged`, `air`. 사거리로 짐작하지 않는다 |
| `canGather` | bool | `false` | 자원을 채집할 수 있다. 채집 스프라이트 변형도 이 값으로 고른다 |
| `canBuild` | bool | `false` | 건물을 짓고 수리할 수 있다 |
| `autoAcquiresTargets` | bool | `true` | idle 상태에서 스스로 적을 찾아 교전한다. 끄면 명령받은 전투만 한다 |
| `countsAsArmy` | bool | `true` | 병력 수 집계와 AI 전투 판단에 포함된다 |
| `armorType` | enum str | `light` | |
| `domain` | enum str | `ground` | `ground` 또는 `air`. `air`는 물 · 벽 · 건물 · 땅의 유닛 위를 곧게 날고, 그림이 56px 위에 그려진다([ADR-0017](adr/0017-flying-units.md)) |
| `attacksGround` / `attacksAir` | bool | `true` | 그 층의 유닛을 공격할 수 있다. 건물은 땅이다. **새 근접 유닛과 공성 유닛은 `attacksAir: false`를 꼭 적는다** |
| `goldCost` / `manaCost` / `foodCost` | int | 0 | |
| `splash` | object | 없음 | `{ "inner": 19.2, "mid": 33.6, "outer": 48 }`. 맞은 유닛의 중심에서 잰 거리(월드 단위). `inner`까지 피해 전부, `mid`까지 절반, `outer`까지 4분의 1. `0 ≤ inner ≤ mid ≤ outer`가 아니면 로그를 남기고 폭발 없이 읽는다. 유닛의 지름이 52~56이므로 `outer`가 그보다 작으면 옆의 유닛에 닿지 않는다 |
| `splash.share` / `maxOthers` / `buildingShare` | number / int / number | 없음 / 제한 없음 / 1 | `share`가 있으면 거리에 따라 줄지 않고 `outer` 안의 가까운 적 `maxOthers`기에게 피해의 그만큼을 준다. 건물에는 `buildingShare`를 더 곱한다 |
| `splash.width` | number | 없음 | `share`와 함께. 원이 아니라 표적 **뒤로** `outer`만큼 뻗는 이 너비의 띠다 |
| `tags` | string[] | `[]` | `living`, `machine`, `undead`, `spirit`, `summoned`, `fairy`(페어리끼리는 치유하지 못한다), `construct`(룬 골렘. 생물도 기계도 아니라 치유도 수리도 안 된다). 안 적으면 생물이다. 치유는 생물에게만 듣는다. 모르는 태그가 있으면 로그를 남기고 그 유닛을 읽지 않는다 |
| `convertsFrom` | string | 없음 | 이 유닛은 그 유닛이 전직한 것이다. 값과 시간은 **추가분**만 적는다. 한 번만 된다(그 유닛이 또 전직한 것이면 거절). 이 유닛을 `produces`에 적은 건물이 훈련 시설이고, 바탕 유닛을 뽑는 건물의 메뉴에도 저절로 나온다 |
| `settleSeconds` | number | 0 | 멈추고 이만큼 지나야 공격한다 |
| `minRange` | number | 0 | 이보다 가까운 적은 치지 못한다(월드 단위). 사거리보다 작아야 한다 |
| `bonusVsAir` / `prefersAir` | number / bool | 0 / false | 나는 적에게 더하는 피해 / 나는 적을 먼저 고른다 |
| `charge` | object | 없음 | `{ "distance": 150, "bonus": 14, "reuseSeconds": 10 }`. 이만큼 곧게 달린 뒤의 첫 근접 타격에 더한다. `stunSeconds`가 있으면 맞은 유닛이 그동안 기절한다(기계와 건물은 아니다) |
| `stopsCharges` | bool | false | 서 있을 때 돌진해 오는 땅의 적을 먼저 찌르면 돌진이 끝난다 |
| `shieldWall` | object | 없음 | `{ "radius": 100, "stillSeconds": 0.8, "reduction": 0.25 }`. 같은 유닛 둘이 `radius` 안에 이만큼 서 있으면 정면 120도의 관통 피해가 준다. `radius`가 0이면 혼자서도 된다 |
| `reveal` | object | 없음 | `{ "seconds": 4, "reuseSeconds": 12 }`. 처음 친 적이 이 동안 안개 속에서도 보인다. `onlyMarked`이면 내 사냥 표식이 있는 적만 |
| `huntsAs` | string | 없음 | 협공할 때의 종. 다른 종끼리만 협공한다. 없으면 표식을 남기지도 쓰지도 않는다([ADR-0025](adr/0025-monsters-and-afflictions.md)) |
| `poison` | object | 없음 | `{ "perSecond": 3, "seconds": 4 }`. 직접 맞은 생물에게 1초마다. 다시 맞으면 시간만 새로 센다 |
| `slow` | object | 없음 | `{ "share": 0.35, "seconds": 2, "reuseSeconds": 7, "onlyAir": true }`. 맞은 유닛의 이동 속도를 줄인다. `onlyMarked`이면 표식이 있는 적만. 센 것 하나만 듣는다 |
| `pursuit` | object | 없음 | `{ "hpShare": 0.35, "speed": 0.15 }`. 체력이 이 비율 아래인 적을 쫓을 때 빨라진다 |
| `recovery` | object | 없음 | `{ "amount": 6, "everySeconds": 1, "afterSeconds": 6 }`. 이만큼 맞지 않고 때리지 않으면 스스로 낫는다. `amount` 대신 `percent`를 적으면 최대 체력의 비율(%)이다 |
| `wreckingHaste` | number | 0 | 건물을 이어서 칠 때 줄어드는 공격 주기의 비율 |
| `unitsPerOrder` | int | 1 | 주문 하나에 나오는 수. 금, 마정석, 시간은 주문 하나의 값이고 **`foodCost`는 한 기의 값**이다 |
| `fusedFrom` | string[2] | 없음 | 이 유닛은 서로 다른 두 유닛이 융합한 것이다. 값과 시간은 **추가분**만 적는다. `maxHp`와 `foodCost`는 두 재료의 합으로 적는다. 어느 건물의 `produces`에도 적지 않는다([ADR-0026](adr/0026-spirits-fuse-and-part.md)) |
| `light` | object | 없음 | `{ "radius": 240, "seconds": 4, "everySeconds": 6 }`. 이 안의 적 하나를 저절로 비춘다 |
| `rangeVsLit` | number | 0 | 내 빛이 있는 적에게 늘어나는 사거리 |
| `haste` | object | 없음 | `{ "seconds": 1, "speed": 0.15 }`. 쏜 뒤 이 동안 빨라진다 |
| `splash.fuseSeconds` | number | 0 | 0보다 크면 폭탄이다. 쏜 때 표적이 서 있던 땅에 떨어지고 이만큼 뒤에 터진다. 그동안 빨간 원이 보인다 |
| `brace` | object | 없음 | `{ "stillSeconds": 2, "armor": 1, "steady": true }`. 이만큼 서 있으면 방어가 는다. `steady`이면 기절하지도 밀리지도 않는다 |
| `farSight` | object | 없음 | `{ "stillSeconds": 2, "sightRange": 13 }`. 이만큼 서 있으면 시야가 이 값이 된다(타일 수) |
| `repair` | object | 없음 | `{ "amount": 8, "flyers": true }`. `attackCooldown`마다 `attackRange` 안의 기계 하나를 고친다. `flyers`이면 부두(`dockRadius`) 옆의 나는 기계도 고친다. 값은 `repairRule`이다 |
| `burn` | object | 없음 | `{ "perSecond": 3, "seconds": 3 }`. 맞은 유닛과 둘레 피해를 받은 유닛이 탄다. 독과 달리 기계도 탄다. 타는 동안 스스로 낫지 못한다 |
| `isRefit` | bool | false | `convertsFrom`과 함께. 전직이 아니라 장비다. 같은 바탕의 다른 장비를 단 유닛도 이것으로 바꿀 수 있고, 체력과 상태가 그대로다([ADR-0027](adr/0027-machines-refit-and-repair.md)) |
| `foldSeconds` | number | 0 | `settleSeconds`와 함께. 0보다 크면 펴는 도중에 그만둘 수 없고, 다시 움직이려면 이만큼 접어야 한다 |
| `hauls` | int | 0 | 0보다 크면 할 일이 없을 때 스스로 유해를 이만큼까지 모아 `storesRemains` 건물로 가져간다([ADR-0028](adr/0028-remains-belong-to-the-ground.md)) |
| `summons` | object | 없음 | `{ "kind": "undead_echo", "radius": 215, "everySeconds": 8, "mostEach": 3, "mostInAll": 12 }`. 적이 가까우면 `radius` 안의 유해 하나를 `kind`로 일으킨다. `mostEach`는 한 기의, `mostInAll`은 한 플레이어의 상한. `kind`에는 `lifeSeconds`가 있어야 한다 |
| `lifeSeconds` | number | 0 | 소환된 유닛이 이만큼 뒤에 사라진다 |
| `drain` | object | 없음 | `{ "share": 0.15, "most": 5 }`. 전투원이 실제로 잃은 체력의 이만큼을 돌려받는다. 한 번의 공격이 맞힌 것을 모두 합쳐 `most`까지 |
| `canBeHealed` | bool | true | false면 무엇으로도 체력이 돌아오지 않는다(언데드) |
| `gathering` | object | 없음 | 종족의 채집. `transmit` `{ "everySeconds": 5, "takes": 12, "gives": 10 }`(자원 옆에서 바로 보낸다), `crewPercent` `[90, 100, 110]`(같은 자원의 1, 2, 3명 이상), `warmUp` `{ "seconds": 10, "percent": 120 }`, `laborer` `{ "unit": "undead_laborer", "remains": 1, "most": 2 }`. `canGather`인 유닛에만. 없으면 그냥 나른다 |
| `scent` | object | 없음 | `{ "radius": 215, "speed": 0.12 }`. 유해가 `radius` 안에 있으면 이만큼 빨라진다. 쓰지는 않는다 |
| `lastStand` | object | 없음 | `{ "hpShare": 0.5, "armor": 2 }`. 체력이 이 비율 이하면 방어력이 는다 |
| `ability` | string | 없음 | MP로 쓰는 기술의 id. 파일 맨 위의 `abilities`에 있어야 한다. 덮어쓰는 파일에서 `""`이면 뺀다 |
| `isPact` | bool | false | 훈련이 끝나면 건물 앞에 서지 않고 플레이어의 대기 목록에 들어간다([ADR-0029](adr/0029-pacts-wait-with-the-player.md)). 그 종족에는 `deliversEvery`가 있는 건물이 있어야 한다 |
| `arrival` | object | 없음 | 균열문으로 나온 유닛만 갖는 힘. `seconds` 동안 `armor`(방어력), `pierceCut`(덜 받는 관통 피해), `firstShotRange`(첫 공격의 사거리), `dash`(한 번 돌진하는 거리). `firstBlast` `{ "radius": 80, "share": 0.5, "maxOthers": 2 }`는 첫 공격이 곁에 주는 몫. `omenSeconds` 뒤에 `radius` 안의 땅의 적을 `slowShare`만큼 `slowSeconds` 동안 느리게 하고, `damage`를 준다(건물에는 `buildingShare`만큼) |
| `nearGate` | object | 없음 | `{ "radius": 155, "armor": 2 }`. 자기 균열문이 `radius` 안에 있으면 방어력이 는다. 문이 여럿이어도 한 번 |
| `burst` | object | 없음 | `{ "radius": 100, "seconds": 3, "everySeconds": 6, "rangeCut": 0.2 }`. 공격하는 동안 표적 둘레의 적에게. `slowShare`는 이동 속도, `rangeCut`은 쏘는 적의 사거리(공성 제외) |
| `breach` | object | 없음 | `{ "everyHits": 3, "bonus": 30 }`. 건물을 때리는 이 번째마다 배율과 방어 없이 더한다 |
| `heal` | object | 없음 | `{ "amount": 10 }`. 있으면 다친 아군(생물)을 치유한다. 한 번 휘두를 때 채우는 체력이고, 사거리와 주기는 `attackRange`와 `attackCooldown`이다. 0보다 커야 한다 |
| `aura` | object | 없음 | `{ "radius": 160, "attack": 2 }`. 중심에서 `radius`(월드 단위) 안의 아군이 때릴 때마다 `attack`만큼 더 준다. 겹치지 않는다. 둘 다 0보다 커야 한다 |

`slow.everyHits`는 이 번째 타격마다만 느리게 하고, `aura.pierceCut`은 둘레의 아군이 받는 관통 피해를 줄이는 비율, `aura.stillSeconds`는 오라가 서기까지 서 있어야 하는 시간입니다.
`attackDamage`가 0이면 무기가 없는 유닛입니다. 적의 유닛을 쫓을 수는 있지만 때리지 않습니다.

파일 맨 위의 `"fusionRule": { "reach": 96, "splitSeconds": 2, "restSeconds": 10 }`은 융합과 분리의 숫자입니다.
파일 맨 위의 `"repairRule": { "hpPerGold": 5, "hpPerMana": 10, "maxHelpers": 2 }`는 수리의 값과 한 기계에 붙는 수입니다.
파일 맨 위의 `"remainsRule": { "seconds": 20, "mostStored": 10 }`는 유해가 땅에 남는 시간과 한 플레이어가 비축하는 수입니다. 유해는 `living`이고 `summoned`가 아니며 날지도 채집하지도 않는 유닛이 남깁니다. `hauls`나 `summons`가 있는 유닛을 뽑는 종족이 있는 경기에만 생깁니다.

파일 맨 위의 `"mpGrades"`는 MP의 등급입니다. `{ "A": { "most": 100, "atStart": 50, "partsPerTick": 6 } }`에서 `partsPerTick`은 틱마다 차는 양이고 300이 MP 1입니다(6이면 초당 0.6).

파일 맨 위의 `"abilities"`는 MP로 쓰는 기술의 목록입니다([ADR-0030](adr/0030-abilities-are-data-and-units-carry-effects.md)). 유닛은 `"ability": "<id>"`로 하나를 갖습니다. 유닛보다 먼저 읽고, 틀린 기술은 이유를 적고 건너뜁니다.

| 키 | 기본값 | 뜻 |
|---|---|---|
| `id`, `grade`, `mpCost`, `reuseSeconds` | 필수 | 등급은 `mpGrades`의 이름. 문구는 `ability.<id>`와 `.about`, 그림은 `command.ability.<id>` |
| `windupSeconds` | 0.3 | 준비 |
| `target` | 필수 | `self`(자신이 가운데), `point`(땅), `unit`(유닛 하나) |
| `side` | 필수 | `self`, `friends`(자신과 동맹), `enemies` |
| `reach`, `radius` | 0 | 사거리와 반경. `unit`에 `radius`가 있으면 그 둘레에도 걸린다 |
| `most` | 0 | 가까운 순서로 이만큼만. 0이면 모두 |
| `only`, `except`, `onlyGround` | 없음 | 걸리는 태그, 걸리지 않는 태그, 나는 유닛 제외 |
| `seconds`, `effect` | 없음 | 걸리는 시간과 효과: `attackSpeed`, `moveSpeed`, `damageTaken`, `rangedTaken`, `armor`, `healPerSecond`, `shield`(값), `silences`, `roots`, `disarms`(참) |
| `isZone` | false | 효과를 걸지 않고 땅에 남긴다. 안에 있는 동안만 듣는다 |
| `after` | 없음 | 효과가 끝난 뒤의 `{ "seconds", 효과... }`. 있으면 두 시간 내내 다시 걸거나 개조할 수 없고 정화되지 않는다 |
| `omenSeconds` | 0 | 자리를 알리고 이만큼 뒤에 일어난다 |
| `stunSeconds`, `cleanses`, `damage`, `heal`, `pull` | 없음 | 기절, 정화, 마법 피해, 그 자리에서 채우는 체력, 가운데로 끄는 거리 |
| `restAfterArrival` | 0 | 강림한 뒤 쓰지 못하는 시간 |
| `canRunItself` | false | 플레이어가 자동으로 맡길 수 있다 |
| `worthFrom` | 1 | AI가 쓰는 대상의 수 |
| `hotkey`, `color` | 필수 | 단추의 글쇠(한 진영에서 겹치지 않게)와 `AARRGGBB` 색 |

파일 맨 위의 `"huntRule": { "markSeconds": 3, "bonus": 8, "immuneSeconds": 5 }`는 협공의 숫자입니다. 덮어쓰는 파일에 없으면 앞의 값이 남습니다.

이미 있는 유닛의 항목은 부분만 적어도 됩니다. **새 id의 유닛이 안 적은 필드는 위 표의 기본값입니다.**

### 새 유닛 넣기

코드를 고치지 않고 데이터만으로 됩니다.

1. `units.json`에 새 `id`로 항목을 넣는다.
2. 맵의 `units`(`"type"`, Tiled 맵은 `kind`)나 `buildings.json`의 `produces`에 그 id를 적는다. `produces`의 첫 유닛이 T 키로 뽑는 유닛이다. AI는 `produces`에서 가장 적은 유닛을 뽑는다.
3. `animations.json`에 그림을 넣는다. 다른 유닛의 그림을 빌리려면 `unitSpriteSets`에 `"새 id": "그림 셋"` 한 줄이면 된다.
   버튼 그림은 `command.train.<id>`이고, 없으면 기본 아이콘이 나온다.

그림이 없는 유닛은 팀 색의 원판으로 그려지고, `data_validate` 테스트가 실패합니다.
맵, `produces`, 세이브, 리플레이에 있는 **모르는 유닛 id는 로그를 남기고 건너뜁니다.** 다른 유닛으로 바뀌지 않습니다.
사거리가 120 이상인 유닛은 투사체를 쏩니다. 그 그림은 `animations.json`의 `unit.<그림 셋>.<팀 색>.projectile`이고, 없으면 노란 점입니다(7장).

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
      "cost": { "gold": 50, "mana": 0, "food": 1 },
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
     현재 archer의 range 230(월드)은 타일로 몇인지 데이터만 봐서는 모른다.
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
      "footprintWidth": 8,
      "footprintHeight": 4,
      "sizeClass": 4,
      "sightRange": 10.0,
      "buildTimeSeconds": 30.0,
      "goldCost": 400,
      "manaCost": 0,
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
| `id` | string | — | 필수. 소문자 + 언더스코어. 전역 고유 |
| `displayName` | string | 건물의 `id` | HUD 표시명 |
| `portrait` | string | `""` | 선택 패널의 그림. 패널은 주인의 색에 맞는 게임 속 그림(`building.<id>.<blue\|red>`)을 먼저 쓰고, 그 클립이 없을 때만 이것을 씁니다. 비면 `--validate-data`가 실패합니다 |
| `maxHp` | number | 800 | |
| `footprintWidth` / `Height` | int | 3 | 맵의 칸 수. 충돌·길찾기 점유와 동일. 우리 맵의 한 칸은 32px이고, 그림에서 땅에 닿는 크기(`clickBox`의 `halfWidth`×2, `below`×2)에 맞춘다 |
| `sizeClass` | int | `footprintWidth` | 짓는 중과 무너진 자리의 그림(`site.<종족>.<크기>`)을 고르고, 무너질 때 폭발의 크기를 정한다. 규칙과 상관없다 |
| `sightRange` | number | 없음 | 64px 기준 타일 수. 0보다 커야 한다. 안 적으면 `footprint`의 큰 쪽 + 3칸인데, 이때는 맵의 타일 크기로 센다 |
| `buildTimeSeconds` | number | 20 | |
| `goldCost` / `manaCost` | int | 0 | |
| `produces` | string[] | `[]` | 유닛 id. 데이터에만 있는 유닛도 된다. 비면 생산 건물이 아님 |
| `providesSupply` | int | 0 | 합이 160을 넘어도 상한은 160이다(`kMaxFoodCapacity`) |
| `isDropOff` | bool | false | 자원 반납 지점 |
| `isMainBuilding` | bool | false | 이걸 모두 잃으면 패배한다 |
| `extracts` | string | 없음 | 자원 id. 이 건물은 그 자원 위에만 서고, 서 있는 동안 그 자원을 캘 수 있게 한다. `footprint`가 자원과 같아야 한다. 다르면 로그를 남긴다 |
| `rest` | object | 없음 | `{ "huntsAs": "beast", "radius": 260, "amount": 8, "everySeconds": 2, "afterSeconds": 3 }`. 싸움에서 벗어난 그 종의 유닛이 둘레에서 낫는다. 여럿이 겹쳐도 하나만 듣는다 |
| `requirements` | (string 또는 string[])[] | `[]` | 완성된 선행 건물의 id. 모두 있어야 한다. 안쪽 목록은 "또는"이다: `["a", ["b", "c"]]`는 a와, b나 c 가운데 하나. 파일에서 뒤에 나오는 건물도 된다. 유닛의 `requirements`도 같다 |
| `trainSlots` | int | 1 | 전직하는 유닛을 한 번에 몇이나 훈련하는지. 직접 뽑는 유닛과 자리를 나눠 쓴다 |
| `attunes` | object | 없음 | `{ "kinds": [...], "manaCost": 25, "seconds": 7 }`. 이 유닛들을 서로 바꾼다. 가까운 유닛 하나가 걸어온다 |
| `quickSplitRadius` | number | 0 | 이 안에서는 분리가 절반의 시간에 끝난다 |
| `restores` | object | 없음 | `{ "kinds": [...], "perSecond": 10, "hpPerGold": 5 }`. 이 유닛들을 하나씩 들여 고친다. 생산과 자리를 나눠 쓴다 |
| `dockRadius` | number | 0 | 벽에서 이 안에 있는 나는 기계를 고칠 수 있다 |
| `autoRepairRadius` | number | 0 | 0보다 크면 명령 칸에 `Auto` 단추가 생긴다. 켜면 이 안의 다친 기계에 둘레의 일꾼을 보낸다 |
| `storesRemains` | bool | false | 수습차가 유해를 내리고, 장송사가 하나를 챙겨 가는 곳 |
| `remainsEvery` | object | 없음 | `{ "seconds": 24, "upTo": 3 }`. 비축이 `upTo`보다 적으면 이만큼마다 하나를 더한다. 여러 채여도 하나다 |
| `remainsHurry` | object | 없음 | `{ "remains": 2, "share": 0.3 }`. 비축을 이만큼 써서 훈련 하나를 이 비율만큼 앞당긴다. 저절로 하고, 취소하면 돌려받는다 |
| `deliversEvery` | number | 0 | 기다리는 계약을 이 초마다 하나씩 부른다. 처음 완성된 하나만 일한다 |
| `descent` | object | 없음 | `{ "reach": 160, "omenSeconds": 3, "food": 10, "restSeconds": 24, "retrySeconds": 6 }`. 기다리는 계약을 `reach` 안의 땅에 인구 `food`까지 내린다. `omenSeconds`는 예고, `restSeconds`는 나온 뒤, `retrySeconds`는 아무도 못 나온 뒤에 쉬는 시간 |
| `isResearch` | bool | false | 일꾼의 Research 메뉴에 나온다. 무엇을 연구하는지는 6장의 `tech.json`에 있다 |
| `hotkey` | string | 없음 | 건설 메뉴에서 이 건물을 고르는 글자 하나(`A`~`Z`). 같은 메뉴에서 겹치면 안 된다. 없으면 단추로만 고른다 |
| `armorType` | enum str | `fortified` | 코드 기본값. JSON 노출 필요 |

이미 있는 건물의 항목은 부분만 적어도 됩니다. **새 id의 건물이 안 적은 필드는 위 표의 기본값입니다.**

### 새 건물 넣기

유닛과 같이 데이터만으로 됩니다.

1. `buildings.json`에 새 `id`로 항목을 넣고, `races.json`에서 그 건물을 지을 종족의 `buildings`에 적는다. 그 종족의 건설 메뉴에 나온다.
2. `animations.json`에 `building.<id>.blue`와 `building.<id>.red`를 넣는다. 버튼 그림은 `command.build.<id>`이고, 없으면 기본 아이콘이 나온다.
3. `strings/ko.json`에 `building.<id>`로 이름을 넣는다("병영부터 지어야 합니다"에 쓴다). 없으면 `displayName`이 나온다.
4. 처음부터 서 있게 하려면 맵의 `buildings`(`"type"`, Tiled 맵은 `kind`)에 그 id를 적는다.

- **건설 메뉴의 차례**는 종족의 `buildings`에 적은 차례입니다. 버튼 칸이 9개이고 하나는 취소이므로 8개까지만 자리에 맞습니다. `isResearch`인 건물은 두 번째 메뉴에 따로 나옵니다.
- **AI**는 이 차례에서 병력을 뽑는 건물과, 그 건물과 유닛이 요구하는 건물을 하나씩 짓습니다. 첫 병력 건물은 금이 남으면 둘까지 짓습니다. 인구가 모자라면 `providesSupply`가 있고 본진이 아닌 첫 건물을 짓습니다. `extracts`가 있는 건물은 자기 쪽 지맥에 하나씩 짓습니다. 그 밖의 건물은 짓지 않습니다.
- 그림이 없는 건물은 차지하는 땅만큼 팀 색의 사각형으로 그려집니다. 그림이나 `ko.json`의 이름이 없으면 `data_validate` 테스트가 실패합니다.
- 맵, `requirements`, 세이브, 리플레이에 있는 **모르는 건물 id는 로그를 남기고 건너뜁니다.**

**`isDropOff`가 좋은 선례입니다.** "타운홀인가"가 아니라 "반납 지점인가"를 묻습니다.
Phase 1에서 다른 enum 분기도 전부 이 형태로 바꿉니다([12](12-ROADMAP.md)).

### 4.5 `races.json`

```jsonc
{
  "races": [
    {
      "id": "human",                      // 필수. 첫 종족은 맵이 쓰는 id의 주인이다
      "displayName": "Human",             // 로비의 버튼
      "buildings": ["human_capital", "human_quarters", "human_muster", "..."],
      "standIns": { "barracks": "human_muster", "warrior": "human_recruit" }   // 옛 맵의 id
    },
    {
      "id": "monster",
      "displayName": "Monster",
      "buildings": ["monster_den", "monster_larder", "monster_hunting_ground", "monster_crystal_pit", "..."],
      "standIns": { "barracks": "monster_hunting_ground", "warrior": "monster_herder" }
    }
  ]
}
```

| 필드 | 타입 | 기본 | 비고 |
|---|---|---|---|
| `id` | string | — | 필수. 세이브와 리플레이에 이 이름으로 적힌다 |
| `displayName` | string | 종족의 `id` | 로비가 영어라서 영어로 적는다 |
| `buildings` | string[] | — | 일꾼이 지을 수 있는 건물. 메뉴와 AI가 이 차례를 따른다. 하나도 없는 종족은 건너뛴다 |
| `standIns` | object | `{}` | 맵의 id → 이 종족의 id. 유닛은 유닛으로, 건물은 건물로만 바꾼다 |

| `buildingRepair` | object | 없음 | 이 종족의 건물이 체력을 되돌리는 **하나뿐인** 방법. 아래 표 |

| `buildingRepair.kind` | 필요한 값 | 뜻 |
|---|---|---|
| `workers` | `hpPerSecond`, `hpPerGold`, `maxHelpers` | 이 종족의 일꾼이 고친다 |
| `regrow` | `percentPerSecond` | 언제나 저절로 |
| `calm` | `percentPerSecond`, `calmSeconds` | 이만큼 맞지 않으면 저절로 |
| `remains`, `mana` | `cost`, `percent`, `reuseSeconds` | 건물의 단추. 값은 유해나 마정석 |

모르는 `kind`, 모자란 값, 그 `kind`가 쓰지 않는 값이 있으면 읽을 때 이유를 적고 거절합니다. `hpPerSecond`, `hpPerGold`, `maxHelpers`, `cost`는 1 이상의 정수입니다.

- 뽑을 수 있는 유닛은 적지 않습니다. 종족의 건물이 `produces`로 정합니다.
- 맵의 본진과 일꾼은 역할로 적으므로 `standIns`에 넣지 않아도 됩니다. 역할은 종족의 본진(`isMainBuilding`)과, 그 건물이 뽑는 일꾼(`canGather`)입니다.
- **첫 종족의 자리를 바꾸지 않습니다.** 종족이 없던 때의 세이브와 리플레이가 모두 첫 종족으로 읽힙니다([ADR-0014](adr/0014-races.md)).
- 목록에 없는 건물을 지으라는 명령은 로그를 남기고 무시합니다. 값도 치르지 않습니다.
- `data_validate`가 종족마다 본진이 일꾼을 뽑는지, 병력을 뽑는 건물이 있는지, 첫 종족의 건물과 유닛이 모두 `standIns`에 있는지 확인합니다.
- 세이브의 모르는 종족은 첫 종족으로 읽습니다. 이미 서 있는 유닛과 건물은 그대로입니다.

### 건물의 목표 추가 필드 `[목표]`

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
      "initialAmount": 1500,
      "gatherAmountPerTrip": 8,
      "gatherDurationSeconds": 1.5,
      "maxGatherers": 2,
      "footprintWidth": 4,
      "footprintHeight": 2
    },
    {
      "id": "mana",
      "displayName": "Mana Vein",
      "initialAmount": 2500,
      "gatherAmountPerTrip": 8,
      "gatherAmountWhenDepleted": 2,      // 바닥난 뒤에도 한 번에 이만큼. 기본 0이면 사라진다
      "needsExtractor": true,             // `extracts`가 이 자원인 건물이 서야 캘 수 있다. 기본 false
      "maxGatherers": 3,
      "footprintWidth": 4,
      "footprintHeight": 2
    }
  ]
}
```

자원의 종류는 아직 코드의 enum(`Gold`, `Mana`)이라 새 자원은 데이터만으로 넣을 수 없습니다.

`initialAmount`는 **룰셋 기본값**이고, 맵의 `entities.json`이 `amount`로 인스턴스별 재정의합니다.

---

## 6. `tech.json`

연구입니다([ADR-0031](adr/0031-research-shares-the-queue.md)). 읽는 코드는 `DataRegistry_Research.cpp`입니다.
다시 읽으면 전에 있던 연구를 모두 바꿉니다. `units.json`과 `buildings.json` 뒤에 읽습니다.

```jsonc
{
  "levels": {                              // 값의 묶음. 칸의 수가 단계의 수다
    "combat": [{"gold": 100, "mana": 50, "seconds": 30}, {"gold": 150, "mana": 100, "seconds": 45}]
  },
  "research": [
    {"id": "melee_attack", "at": ["human_smithy"], "levels": "combat", "attackLine": "melee", "damagePercent": 5},
    {"id": "command_drill", "at": ["human_spire"], "levels": "first", "ability": "battle_cry", "change": {"radius": 25}}
  ]
}
```

| 필드 | 설명 |
|---|---|
| `id` | 줄의 이름. 유닛의 id와 겹치면 안 된다. 단계는 `<id>.1`, `<id>.2`로, 대기열과 세이브에 나온다 |
| `at` | 연구하는 건물들 |
| `levels` | 위의 묶음 이름 |
| `attackLine` + `damagePercent` | `units.json`의 `attackLine`(`melee`, `ranged`, `air`)이 같은 유닛의 기본 피해가 단계마다 이만큼 는다 |
| `defends` + `takenPercent` | `ground` 또는 `air`로 움직이는 유닛이 받는 일반 공격 피해가 단계마다 이만큼 준다. 일꾼과 소환된 유닛은 아니다 |
| `units` + `speedPercent` | 그 유닛들의 기본 이동 속도. 그 가운데 하나를 만들 수 있어야 연구할 수 있다 |
| `mp` | 기술이 있는 모든 유닛의 최대 MP |
| `ability` + `change` | 그 기술에 더할 값: `mpCost`, `reach`, `radius`, `seconds`, `windupSeconds`, `shield`, `idleSeconds`(후유증의 마지막 이만큼은 다시 걸리지 않기만 한다). 0보다 작으면 준다 |

퍼센트는 정수이고 같은 줄 안에서 더합니다. 문구는 `strings/ko.json`의 `research.<id>`와 `research.<id>.about`, 단추 그림은 `animations.json`의 `command.research.<id>`입니다. `--validate-data`가 둘 다 있는지 봅니다.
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
unit.<set>.<team색>.projectile    그 유닛이 쏘거나 던지는 것. 예: unit.pegasus.blue.projectile
unit.<set>.<team색>.death         쓰러지는 동작. 한 번 돌고 마지막 장이 누워 있다가 땅으로 가라앉는다. 그림의 정확히 두 배로
                                  그려야 한다. 없으면 먼지만 난다
building.<id>.<team색>            예: building.barracks.red
site.<종족>.<칸>.<team색>         짓는 중의 그림. 한 종족의 건물이 크기(sizeClass)마다 함께 쓴다. 예: site.human.3.blue
ruin.<종족>.<칸>.<team색>         무너진 자리의 그림. 나누는 방법은 site 와 같다. 둘 다 그림의 정확히 두 배로 그려야 한다.
                                  없으면 짓는 동안 완성된 그림이 보이고, 무너진 자리에는 아무것도 남지 않는다
resource.<id>.<단계>              예: resource.gold.3
effect.fire.<1~3>                 손상된 건물의 불. 작은 것부터 큰 것까지. anchor 는 불이 시작되는 바닥
effect.<이름>[.big]               한 번 돌고 끝나는 효과: flash, hit, blast, dust, gather, heal, magic.cyan/violet/gold, descend.
                                  효과의 길이에 맞춰 돌므로 fps 는 쓰지 않는다. hit, blast, dust 는 반지름 60 이상일 때 .big
world.remains                     땅에 남은 유해. anchor 는 유해의 자리
world.ground                      땅 전체에 원래 크기로 반복되는 그림
world.tileset                     물가의 잔디. 왼쪽 위 3x3 타일(64px)이 가장자리가 있는 잔디 덩어리이고, 그 오른쪽 2x2 타일의
                                  네 모서리에는 물이 대각선으로만 닿은 칸에 그릴 둑 조각이 있어야 한다(나머지는 투명)
world.water                       막힌 칸(blockedTiles)을 채우는 그림. 원래 크기로 반복된다
```

`Unit::spriteActionKey()`가 `move.mana` 같은 접미 키를 만들고,
`UnitViewModel`이 `unit.<set>.<team>.` 접두사를 붙여 조회합니다.

그림 경로(`texture`)는 Tiny Swords 폴더가 기준입니다. 직접 만든 그림은 `../../art/...`로 적습니다.
`cursor.*`의 `anchorX`, `anchorY`는 그림에서 눌리는 점이고 `displayW`, `displayH`는 화면에서의 크기입니다. 넷 다 적습니다.
`lobby.background.*`의 `anchorX`, `anchorY`는 풍경(`lobby.background`, 640×360)에서의 자리에 음수를 붙인 값입니다. 부분의 이름은 코드가 정합니다.
`trim: true`는 프레임마다 투명한 여백을 잘라 `displayW/H`에 맞춥니다. 프레임마다 배율이 달라지므로,
도트 그림은 `trim: false`에 `displayW/H`를 `sourceW/H`의 정수배로 둡니다.

**`shadowW`는 게임이 발밑에 그리는 그림자의 폭입니다.** 높이는 폭의 0.4배이고, 유닛의 위치가 가운데입니다.
없으면 그리지 않습니다. Tiny Swords 시트에는 그림자가 이미 들어 있습니다. 직접 만든 유닛은 모든 동작에 같은 값을 적습니다.
다르면 동작이 바뀔 때 그림자가 커졌다 작아집니다.

**`projectile` 클립은 날아가는 화살이나 창입니다.** 오른쪽을 보게 그리면 게임이 날아가는 쪽으로 돌립니다.
그림의 가운데가 길을 따라가므로 `anchorX/Y`는 쓰지 않습니다. 클립이 있으면 쏠 때의 불꽃을 그리지 않습니다.
`launchHeight`는 손을 떠나는 높이입니다(발에서부터, 화면 px). 없으면 가슴 높이인 44입니다. 맞는 높이는 늘 44이고,
화면에만 쓰입니다. 규칙에서는 발에서 발로 납니다.

**`hitFrame`은 공격 클립에서 무기가 닿는 프레임입니다**(0부터 셉니다. 화살은 시위를 놓는 프레임).
이 값이 있으면 게임은 `fps`를 쓰지 않고 유닛의 실제 공격에 맞춥니다. 그 앞의 프레임은 준비 시간에,
그 프레임부터는 회복 시간에 고르게 나눕니다. 그래서 공격 속도를 바꿔도 피해가 들어갈 때 무기가 닿습니다.
`0`이면 닿는 모습으로 시작하는 시트이므로 준비하는 동안 마지막 프레임을 보여 줍니다.
기계처럼 그림이 한 장뿐이면 공격 클립도 한 프레임으로 두고 `0`을 적습니다.
없으면 다른 동작처럼 화면 시계로 돕니다. 유닛의 공격 클립에는 꼭 적습니다(일꾼은 `attack.knife`).
`rts_sim_scenarios`가 모든 유닛을 확인합니다.

`death` 클립의 `hitFrame`은 땅에 닿는 프레임입니다. 이 클립은 `fps`대로 돕니다. 공중 유닛은 그때까지 하늘에서 떨어지고,
그림자(`shadowW`)는 그때까지만 그립니다.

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
    "command.build.about": "단추나 단추에 적힌 키로 ...\n왼쪽 클릭으로 ...",  // 그 아래의 설명. \n 으로 줄을 나눈다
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

### `visual_scale.json`

건물과 자원의 **그림**을 `animations.json`의 크기보다 얼마나 크게 그리는지 적습니다 `[code: loadVisualScale]`. 시뮬레이션은 읽지 않습니다([ADR-0032](adr/0032-hud-and-picture-sizes.md)).

```jsonc
{
  "categories": { "main": 1.70, "production": 1.50 },
  "buildings": { "human_capital": "main",                                   // 분류의 배율
                 "human_spire": { "category": "research", "scale": 1.6 } }, // 자기 배율이 먼저
  "resources": { "gold": "gold" }
}
```

- 크기와 앵커에 함께 곱합니다. 공사장, 폐허, 미리보기, 막대도 따라옵니다. 적지 않은 건물은 원래 크기입니다.
- 없는 분류나 건물, 0 이하이거나 너무 큰 배율은 읽을 때 거절합니다.
- 새 건물을 넣거나 배율을 바꾸면 `clickBox`도 고칩니다.

### `clickBox` (`buildings.json`, `resources.json`)

`{ "halfWidth": 143, "above": 136, "below": 61 }`. 자리에서 어디까지를 눌러야 그 건물이나 자원인지입니다. 240까지입니다. **클릭은 시뮬레이션이 답하므로 이 값은 규칙입니다.** 바꾸면 `kSimVersion`을 올립니다. 그림과 1px 넘게 다르면 `rts_readability`가 실패합니다.

### `terrain.json`

맵에 칠하는 땅과 맵에 놓는 부속품입니다 `[code: loadTerrain]`. 맵에서 쓰는 법은 [04](04-MAP-FORMAT.md) 9장에 있습니다.

```jsonc
{
  "themes": [
    { "id": "rock", "name": "바위산", "mapLand": "#7A7265", "mapLiquid": "#4C6E8C",   // 미니맵과 로비 그림의 색
      "ground": "…", "liquid": "…", "shore": "…", "edges": "…",
      "cliff": "…" }                                                                   // 그림 다섯 장
  ],
  "props": [
    { "id": "spire", "theme": "rock", "name": "돌기둥", "texture": "…", "w": 92, "h": 120, "blocks": [5, 2] }
  ]
}
```

- 땅의 차례가 겹치는 차례입니다. 뒤의 땅이 앞의 땅 위로 넘어옵니다. 첫째는 땅을 적지 않은 맵의 땅이고 `edges`가 없습니다.
- `blocks`는 막는 크기의 가로와 세로입니다. 맵의 칸과 상관없이 16px 단위로 적고, 자리에서 위로 셉니다. 로더가 맵의 칸으로 반올림합니다. 없으면 밟고 지나갑니다. **이 값은 경기의 결과를 바꿉니다.**
- `w`와 `h`는 `scripts/theme_sheets.py`가 그림을 만들며 적습니다. Tiled 팔레트(`data/maps/tilesets/`)도 이 스크립트가 함께 만듭니다.
- 땅과 부속품은 끝에만 더합니다. 이미 만든 Tiled 맵이 차례를 번호로 적어 두기 때문입니다.
- `cliff`는 그 땅의 절벽과 비탈길이고 `scripts/cliff_sheets.py`가 만듭니다. 위 28px이 바위, 32px부터 128px이 비탈길입니다.
- 땅은 256가지까지입니다.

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
- 인원과 그림은 맵 파일에서 뽑으므로 적지 않습니다. 세 자리 이상인 맵에서는 로비가 `lobby.mode.<id>`(`ffa`, `teams`, `duel`)를 고르게 합니다.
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
[ ] 참조 무결성: produces / requirements / tech.json 의 id가 전부 존재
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

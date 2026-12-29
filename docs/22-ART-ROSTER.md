# 22. 그림 명부: 무엇을 만들었고 무엇이 남았나

> **상태: 드워프 유닛 12종이 게임에 들어갔다.** 나머지는 1장의 순서대로 만든다.

작성: 2026-12-29. 규격은 [15장](15-RACE-DESIGN.md) 7장, 처음 두 유닛을 만든 과정은 [16장](16-ART-TEST-ORC-WARRIOR.md)과 [18장](18-ART-TEST-PEGASUS.md)에 있습니다.
이 문서는 종족 하나를 한 번에 만드는 방법과 남은 그림의 목록입니다.

---

## 1. 명부와 순서

빌린 그림(Tiny Swords 등)은 상업용이 아니므로 출시 전에 모두 바꿔야 합니다.

| 순서 | 묶음 | 우리 그림 | 빌린 그림 |
|---|---|---|---|
| 1 | **드워프 유닛 12** | ✅ 12 | 0 |
| 2 | 요정족 유닛 15 (수호자, 장궁병, 사슴, 등불, 꽃가루, 정령 10) | 0 | 15. 정령은 입자 그림이다 |
| 3 | 몬스터 유닛 12 | 1 (`monster_herder`). 여섯은 오크 전사를 크기만 바꿔 쓴다 | 11 |
| 4 | 인간 유닛 13 | 1 (`human_skyguard`) | 12 |
| 5 | 건물 약 40 | 채취소만 | 나머지 |
| 6 | 언데드와 마족 | 종족이 `master`에 들어온 다음 | |
| 7 | 금광, 지형, UI, 명령 단추, 효과 | 지맥만 | 나머지 |

---

## 2. 한 종족을 만드는 방법

PixelLab으로 한 유닛에 3~4회가 듭니다. 드워프 12종에 **41회**를 썼습니다(만들기 10, 고치기 4, 동작 27). 기준 그림과 동작을 다시 뽑은 적은 없습니다.

1. **기준 그림**: Pixen, `side · east`, Single color outline, Medium detail, 배경 제거. 3장의 문장을 쓴다.
2. **캔버스에 놓기**: 땅의 유닛은 96×96에서 발이 (48, 88), 비행 유닛은 128×128에서 가운데가 64. 도트를 늘리거나 줄이지 않는다.
3. **동작**: PixMiniMax. 대기와 공격은 8장에 첫 그림을 마지막 그림으로도 준다. 달리기는 12장에 마지막을 비운다.
4. **`art/<유닛>/<유닛>_<동작>_raw.png`** 로 저장한다. 프레임을 한 줄로 놓고 색은 받은 그대로 둔다.
5. **`py scripts/unit_sheets.py [유닛]`** 이 게임이 읽는 시트, 빨강 팀, 아이콘, 투사체를 만든다. 쓸 프레임과 손질은 모두 이 스크립트에 있다.
6. `data/animations.json`에 `unit.<유닛>.<팀>.<동작>`을 적고, `data/units.json`의 `portrait`와 `command.train.<유닛>`은 `_icon.png`를 가리킨다.

**스크립트가 하는 일**

| 일 | 까닭 |
|---|---|
| 색 16개를 유닛의 프레임에서 고른다 | 유닛마다 팔레트를 손으로 정하지 않아도 된다. 외곽선 1, 팀 색 3, 나머지 12 |
| 파랑을 밝기로 나눠 팀 색 세 개로 바꾼다 | 받은 파랑은 유닛마다 다르다. 강철도 푸르지만 채도가 낮아 구별된다 (OKLab 0.07) |
| 달리기의 머리를 기준 그림에 맞춘다 | 제자리에서 뛰지 않고 조금씩 흘러간다 |
| 달리기의 한 바퀴를 골라 쓴다 | 대개 8장마다 같은 다리로 돌아온다 |
| 기계 넷의 이동과 대기를 직접 만든다 | 차체가 도트까지 같다. 궤도의 마디가 한 장에 1도트씩 돌고 몸체가 1도트 떨린다 |
| 광부의 바구니를 비우고 금과 마정석을 담는다 | 나르는 것이 보인다 |

---

## 3. 드워프

2.5등신이고 넓고 낮은 네모입니다. 무릎까지 오는 주황 수염, 구리와 검은 쇠가 종족의 색입니다.

| 유닛 | 크기 | 시드 (기준 · 대기 · 이동 · 공격) | 치는 장 | 팀 색 |
|---|---|---|---|---|
| 채굴공 `dwarf_miner` | 56×44 | 231 · 433 · 423 · 403 | 4 | 7~12% |
| 측량사 `dwarf_surveyor` | 56×44 | 281 · 435 · 425 · 405 | 2 | 19~22% |
| 방벽병 `dwarf_bulwark` | 56×44 | 221 · 432 · 422 · 402 | 4 | 17~19% |
| 화승총병 `dwarf_musketeer` | 56×44 | 211 · 431 · 421 · 401 | 3 | 21~25% |
| 정비공 `dwarf_fitter` | 56×44 | 271 · 434 · 424 · 404 | 3 | 10~12% |
| 룬 골렘 `dwarf_rune_golem` | 64×56 | 241 · 436 · 426 · 406 | 4 | 11~12% |
| 궤도차 `dwarf_chassis` | 72×48 | 201, 고치기 301 · 연기 415 · 공격 407 | 4 | 9~11% |
| 불꽃 분사차 `dwarf_flamer` | 80×64 | 고치기 302 · 공격 408 | 3 | 11~12% |
| 별쫓이 포차 `dwarf_flak` | 80×64 | 고치기 303 · 공격 409 | 2 | 12% |
| 천둥 이동포 `dwarf_howitzer` | 80×64 | 고치기 304 · 공격 410 | 1 | 8~9% |
| 태엽매 `dwarf_clockhawk` | 72×60 | 261 · 비행 413 · 공격 414 | 3 | 25% |
| 중폭격 비행선 `dwarf_zeppelin` | 96×68 | 251 · 공격 412 (비행은 공격에서 폭탄을 뺀 것) | 1 | 39% |

팀 색의 기준은 20%입니다. 넷만 넘습니다. 게임의 싸움에서는 파랑과 빨강이 모두 구별됐지만, 광부와 이동포가 가장 약합니다.

### 3.1 기준 그림의 문장

보병 다섯은 아래의 틀에 유닛마다 다른 부분을 넣었습니다.

```text
super-deformed chibi dwarf <역할>, 2.5 heads tall, huge head on a very short wide square body, full body, side view facing right, standing ready. <수염과 머리>. <손에 든 것>. <파란 옷>, <장화>. No ground shadow.
```

| 유닛 | 수염과 머리 | 손과 등 | 옷 |
|---|---|---|---|
| 채굴공 | Big bushy orange beard, round copper miner's helmet with a small yellow lamp on the front | One hand holds an iron pickaxe resting low in front on the right. A big wicker ore basket on the back | Bright blue shirt with rolled sleeves and bright blue trousers, brown leather apron |
| 측량사 | Gray braided beard, wide-brimmed brown leather hat with a bright blue band | One hand holds a short copper pistol pointing right at chest height, a long brass telescope is strapped across the back | Wide bright blue cloak covering the back and body down to the knees |
| 방벽병 | Big bushy orange beard, heavy dark iron helmet covering the brow | One arm holds a huge rectangular tower shield in front on the right, as tall as the body, its face painted bright blue with an iron rim and copper rivets. The other hand holds a short iron war hammer | Dark iron plate armor, bright blue cloth skirt |
| 화승총병 | Big bushy orange beard down to the belt, round dark iron helmet with a copper rim | Both hands hold one long copper-barreled musket pointing forward to the right at chest height | Long bright blue coat reaching the knees, brown leather belt |
| 정비공 | Big bushy orange beard tied in a braid, bald head with round brass goggles over the eyes | Both hands hold one huge iron wrench in front on the right. A round copper steam tank with a small pipe on the back | Bright blue work overalls covering the body and legs |

```text
hulking stone golem built by dwarves, short legs and a massive square torso, small head sunk between the shoulders, huge stone fists hanging to the knees, full body, side view facing right, standing ready. Rough warm gray stone blocks held together by copper bands, glowing orange runes carved into the chest and fists, orange glowing eyes. A wide bright blue cloth banner hangs from the waist to the knees and a bright blue cloth drapes over the shoulder. No ground shadow.
```

```text
small fantasy steam-powered tracked war machine, side view facing right, full vehicle. A low heavy boxy hull of dark iron plates with copper rivets rolling on one long caterpillar track with round iron wheels. A round copper boiler with a short smokestack at the back, a blunt iron ram plate at the front on the right. A flat empty round turret mount on top. Wide bright blue painted armor panels along the whole side of the hull. No people, no gun, no ground, no shadow.
```

```text
heavy fantasy bomber airship built by dwarves, side view facing right, whole airship in flight. A big fat egg-shaped balloon made of bright blue cloth panels bound with dark iron ribs and copper rivets, blunt copper nose cap on the right, small tail fins on the left. Under it hangs a short dark iron gondola with a copper steam engine, a propeller at the back and round black bombs hanging below. No people, no ground, no shadow, no clouds.
```

```text
clockwork mechanical hawk built by dwarves, side view facing right, in flight, whole bird. Body of copper plates and visible brass gears, dark iron hooked beak, one glowing orange eye, iron talons tucked. One huge wing of dark iron feathers with wide bright blue cloth stretched between them is raised up and back, the far wing shows behind it, a fan tail of bright blue cloth. A small gun barrel under the chest pointing right. No ground, no shadow.
```

**개조하는 기계 셋은 새로 그리지 않고 궤도차의 그림을 고쳤습니다.** 문장 끝에 `Keep the blue armor hull, the caterpillar track and their position exactly the same.`를 넣으면
차체가 도트까지 그대로여서, 장비를 바꿔도 같은 차로 보이고 궤도를 한 번만 만들면 됩니다.

### 3.2 알게 된 것

- **동작의 문장에는 끝나는 자세까지 적는다.** `then lowers the musket back to the ready stance, feet planted`.
- **`flash`는 몸 전체를 물들일 수 있다.** 포차의 한 장은 온통 금색이라 뺐고, 분사차의 두 장은 노즐만 남겼다.
- 불꽃과 연기가 그림에 들어 있으므로 투사체에도 그림을 줘서 게임의 불꽃과 겹치지 않게 했다. 투사체(`art/dwarf_shots/`)는 스크립트가 찍는다.
- 비행선의 제자리 비행은 김이 풍선 위에 하얗게 떠서 버리고 공격의 프레임을 다시 썼다.

### 3.3 남은 것

- 이동포를 펼친 모습은 없다. 펼치는 중에도 같은 그림이다.
- 기계의 그림(폭 약 110px)은 부딪히는 원(지름 56px)보다 넓어서, 붙어 서면 서로 가린다.
- 죽는 동작과 건물은 없다.

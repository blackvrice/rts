# 22. 그림 명부: 무엇을 만들었고 무엇이 남았나

> **상태: 드워프 12종, 요정족 15종, 몬스터 11종, 인간 13종, 언데드 13종, 마족 11종의 유닛과 여섯 종족의 건물 59종이 게임에 들어갔다.** 금광과 땅, 물, UI, 효과도 우리 그림이다. 남은 것은 1장의 10이다.

작성: 2026-12-29. 규격은 [15장](15-RACE-DESIGN.md) 7장, 처음 두 유닛을 만든 과정은 [16장](16-ART-TEST-ORC-WARRIOR.md)과 [18장](18-ART-TEST-PEGASUS.md)에 있습니다.
이 문서는 종족 하나를 한 번에 만드는 방법과 남은 그림의 목록입니다.

---

## 1. 명부와 순서

빌린 그림(Tiny Swords 등)은 상업용이 아니므로 출시 전에 모두 바꿔야 합니다.

| 순서 | 묶음 | 우리 그림 | 빌린 그림 |
|---|---|---|---|
| 1 | **드워프 유닛 12** | ✅ 12 | 0 |
| 2 | **요정족 유닛 15** (숲지기, 장궁수, 사슴, 페어리 2, 정령 10) | ✅ 15 | 0 |
| 3 | **몬스터 유닛 12** (`monster_herder`는 우리 오크 전사를 쓴다) | ✅ 12 | 0 |
| 4 | **인간 유닛 14** (`human_skyguard`는 [18장](18-ART-TEST-PEGASUS.md)의 천마 기사) | ✅ 14 | 0 |
| 5 | **건물 40** (인간 7장, 드워프 8장, 요정족 9장, 몬스터 10장) | ✅ 40 | 0 |
| 6 | **언데드 유닛 13** (12장) | ✅ 13 | 0 |
| 6-1 | **언데드 건물 9** (13장) | ✅ 9 | 0 |
| 6-2 | **마족 유닛 11** (14장) | ✅ 11 | 0 |
| 6-3 | **마족 건물 10** (15장) | ✅ 10 | 0 |
| 7 | **금광, 땅, 물, 물가** | ✅ | 0 |
| 8 | **UI, 명령 단추, 커서** (16장) | ✅ | 0 |
| 9 | **효과** (불, 폭발, 먼지, 치유, 강림, 유해) (17장) | ✅ | 0 |
| 10 | **죽는 동작** (19장) | 77종 모두 | 0 |
| 11 | 옛 유닛과 옛 건물 | 없음 | 여섯 종족의 경기에는 나오지 않는다 |

---

## 2. 한 종족을 만드는 방법

PixelLab으로 한 유닛에 3~4회가 듭니다. 드워프 12종에 **41회**(만들기 10, 고치기 4, 동작 27), 요정족 15종에 **58회**(만들기 19, 동작 39), 몬스터 11종에 **51회**(만들기 13, 고치기 1, 동작 37), 인간 12종에 **54회**(만들기 12, 동작 42)를 썼습니다. 다시 뽑은 동작은 와이번의 비행, 시민과 장창병의 공격입니다.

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
| 광부의 바구니를 비우고 금과 마정석을 담는다. 숲지기, 굴고블린, 시민의 바구니에는 더미를 얹는다 (`BASKETS`) | 나르는 것이 보인다 |
| 쏘는 유닛의 그림에서 날아가는 화살과 공을 지운다 (`SHOOTERS`, `CUTS`) | 게임이 투사체를 따로 그린다 |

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
- 건물은 없다. 죽는 동작은 19장에 있다.

---

## 4. 요정족

엘프는 길고 날씬하며 은빛 머리, 상아색, 옅은 나무색을 씁니다. 정령은 사람이 아니라 원소가 뭉친 작은 몸이고, 합친 정령은 두 원소가 한 몸에 보입니다.
**모든 정령이 파란 천을 두릅니다.** 물과 폭풍을 파랗게 그리면 팀 색과 섞이므로 물은 청록, 번개는 노랑입니다.

사슴과 뇌운령은 128×128(발과 아래 끝이 104), 나머지는 96×96(88)입니다. 떠 있거나 도는 일곱은 대기와 이동이 같은 시트(`_fly`)입니다.

| 유닛 | 크기 | 시드 (기준 · 대기 · 이동 · 공격) | 치는 장 | 팀 색 |
|---|---|---|---|---|
| 숲지기 `fae_keeper` | 56×48 | 501 · 641 · 621 · 601 | 4 | 14~16% |
| 장궁수 `fae_longbow` | 56×48 | 502 · 642 · 622 · 602 | 4 | 14~15% |
| 사슴 궁기병 `fae_stag` | 76×72 | 503 · 643 · 623 · 603 | 5 | 15~18% |
| 등불 페어리 `fae_lantern` | 48×44 | 504 · 비행 631 · 604 | 3 | 10% |
| 꽃가루 페어리 `fae_pollen` | 52×48 | 505 · 비행 632 · 605 | 3 | 10% |
| 불씨 `fae_fire` | 48×48 | 506 · 644 · 624 · 606 | 4 | 11~14% |
| 물결 `fae_water` | 48×48 | 507 · 645 · 625 · 607 | 5 | 16~20% |
| 산들 `fae_wind` | 48×48 | 524 · 비행 633 · 608 | 4 | 17% |
| 흙결 `fae_earth` | 52×44 | 509 · 646 · 626 · 609 | 4 | 11~12% |
| 증기령 `fae_steam` | 60×60 | 510 · 647 · 627 · 610 | 4 | 21~24% |
| 잿바람 `fae_cinder` | 60×60 | 521 · 비행 634 · 611 | 4 | 9~13% |
| 용암령 `fae_magma` | 64×60 | 512 · 648 · 628 · 612 | 4 | 16~23% |
| 뇌운령 `fae_storm` | 72×60 | 513 · 비행 635 · 613 | 4 | 17~18% |
| 갯벌령 `fae_silt` | 64×56 | 514 · 비행 636 · 614 | 4 | 15~21% |
| 모래폭풍 `fae_sand` | 60×60 | 515 · 비행 637 · 615 | 4 | 24% |

### 4.1 기준 그림의 문장

모두 `full body, side view facing right`와 `No ground, no shadow.`를 넣었습니다.

| 유닛 | 문장의 핵심 |
|---|---|
| 숲지기 | super-deformed chibi elf gardener, 2.5 heads tall, huge head on a slender short body. Very long pointed ears swept back, long silver hair, a hat made of one big green leaf. One hand holds a small curved sickle low in front on the right. A pale wicker basket on the back. Bright blue tunic and wide bright blue apron down to the knees |
| 장궁수 | super-deformed chibi elf archer. Long silver hair in a ponytail. One hand holds a huge curved pale wooden longbow as tall as the body upright in front on the right. Bright blue hooded cloak down to the knees, ivory leather armor |
| 사슴 궁기병 | chibi elf archer riding a big stag. Light cream coat, large pale branching antlers, four short legs all visible on the ground. A wide bright blue cloth drapes over the stag's back and flank |
| 등불 페어리 | tiny chibi lantern fairy in flight. Short golden hair, bright blue leaf-petal dress. Four pale ivory dragonfly wings on the back raised up. Both hands hold a big glowing round golden paper lantern in front |
| 꽃가루 페어리 | tiny chibi flower fairy in flight. Long pink hair with a big pink flower on top, wide bright blue petal skirt. Two big round pale yellow butterfly wings. Both hands hold an open pink flower full of golden pollen |
| 불씨 | small cute fire spirit, a living flame with a big round head and a short stubby body, two short arms and two short legs. A tall flame of hair curling up and back. A wide bright blue cloth scarf, its long end flying behind |
| 물결 | small cute water spirit, a living drop of sea-green water. Body of green teal water with pale mint highlights, a curling wave of white foam as hair. A wide bright royal blue cloth sash |
| 산들 | small cute chubby cloud-like wind spirit, **not human**. A big round white ball of swirling air as the head with a spiral curl on top. No legs: the lower body is a wide spinning white and pale green tornado with clear spiral stripes, narrow at the bottom |
| 흙결 | small sturdy earth spirit, a living boulder with a big round mossy stone head, two big stone fists and two short stone legs. One small sprout on top of the head. A wide bright blue cloth around the waist |
| 증기령 | big steam spirit, a tall round body of thick white steam clouds rising from a wide black iron cauldron belly with glowing orange embers inside. A wide bright blue cloth cape |
| 잿바람 | big chunky chibi ash wind spirit, an angry whirlwind of dark charcoal smoke and glowing orange embers. Huge round head of black ash with tall orange flame hair. No legs: the whole lower body is a wide spinning tornado of dark ash with bright orange fire stripes |
| 용암령 | huge lava spirit, a massive hunched body of black volcanic rock with wide cracks of glowing lava, a crater of bubbling lava on the back, two huge rock fists dripping lava. A wide bright blue cloth hangs from the waist |
| 뇌운령 | big thundercloud spirit floating in the air, a wide puffy dark gray storm cloud body with a big face, two zigzag yellow lightning bolts hang below the cloud instead of legs. A wide bright blue cloth scarf |
| 갯벌령 | big swamp mud spirit, a heavy round slumped body of wet olive brown mud, green reeds and cattails on the head and back, the lower body is a wide mound of mud. A wide bright blue cloth draped over the shoulder |
| 모래폭풍 | big sandstorm spirit, a tall spinning whirlwind of golden yellow sand with brown rocks flying around in it, a head wrapped in a bright blue desert turban and veil, the lower body is a narrow spinning tornado of sand |

### 4.2 알게 된 것

- **회오리 몸은 `No legs:`로 시작해야 나온다.** `instead of legs`만 쓴 잿바람은 사람의 다리가 나왔고, 산들은 사람 얼굴이 됐다. 이 둘만 다시 만들었다.
- **숨쉬기에 `swells`를 쓰면 구름은 두 배로 부푼다.** 증기령의 대기는 앞의 세 장만 오가며 쓴다.
- **발사하는 문장에 `is gone at once`를 넣어도 한두 장에는 화살이 남는다.** 스크립트가 지운다.
- 물 자신의 청록은 팀 색으로 세지 않도록 물결만 규칙이 다르다(`is_fae_blue`).
- 투사체 9종은 `art/fae_shots/`에 스크립트가 찍는다.

### 4.3 남은 것

- 합치는 순간과 나뉘는 순간의 동작, 건물은 없다. 죽는 동작은 19장에 있다.
- 합친 정령의 그림(폭 110~140px)은 부딪히는 원(지름 64px)보다 넓어서, 붙어 싸우면 서로 많이 가린다.

---

## 5. 몬스터

사람 꼴보다 짐승이 많습니다. 고블린과 오우거는 황토색과 흙색 살이고 초록 살은 쓰지 않습니다. 짐승도 파란 천이나 스카프를 둘러 편을 알아봅니다.
멧돼지, 독창수, 지룡, 오우거, 하피, 와이번은 128×128(발과 아래 끝이 104), 나머지는 96×96(88)입니다. 하피와 와이번은 대기와 이동이 같은 시트(`_fly`)입니다.

| 유닛 | 크기 | 시드 (기준 · 대기 · 이동 · 공격) | 치는 장 | 팀 색 |
|---|---|---|---|---|
| 굴고블린 `monster_burrower` | 56×44 | 701 · 841 · 821 · 801 | 5 | 14~15% |
| 그물꾼 `monster_netter` | 56×44 | 702 · 842 · 822 · 802 | 4 | 25~30% |
| 갈퀴늑대 `monster_wolf` | 60×44 | 703 · 843 · 823 · 803 | 4 | 11~13% |
| 철갑멧돼지 `monster_boar` | 72×52 | 704 · 844 · 824 · 804 | 5 | 25~27% |
| 독창수 `monster_venom` | 72×48 | 705 · 845 · 825 · 805 | 4 | 16~18% |
| 늪거미 `monster_spider` | 68×48 | 706 · 846 · 826 · 806 | 5 | 19~20% |
| 고대 지룡 `monster_basalt` | 96×64 | 707(고치기 731) · 847 · 827 · 807 | 5 | 26~28% |
| 바위트롤 `monster_troll` | 64×60 | 708 · 848 · 828 · 808 | 3 | 13~16% |
| 오우거 `monster_ogre` | 72×68 | 709 · 849 · 829 · 809 | 4 | 9~10% |
| 하피 `monster_harpy` | 72×64 | 722 · 비행 830 · 810 | 4 | 28~35% |
| 와이번 `monster_wyvern` | 96×76 | 711 · 비행 832 · 811 | 4 | 22% |

### 5.1 기준 그림의 문장

모두 `side view facing right`와 `No ground, no shadow.`를 넣었습니다. 짐승은 `whole creature`, 사람 꼴은 `super-deformed chibi …, full body`로 시작합니다.

| 유닛 | 문장의 핵심 |
|---|---|
| 굴고블린 | goblin digger, 2.5 heads tall, small hunched short body. Ochre yellow-brown skin, very long pointed ears, big hooked nose, a leather miner's cap. One hand holds a short bone pickaxe low in front on the right. A big wicker basket on the back. Bright blue ragged shirt and wide bright blue trousers |
| 그물꾼 | goblin net thrower, small wiry short body. One hand holds a bundled rope net with round stone weights low in front on the right. Wide bright blue hooded cape over the head and back down to the knees |
| 갈퀴늑대 | chibi wild wolf standing on four legs. Warm brown fur with a long shaggy cream mane, very big curved bone claws, bushy tail. A wide bright blue cloth scarf is tied around the neck. No rider, no saddle |
| 철갑멧돼지 | chibi armored war boar on four short legs. Massive heavy front, dark brown bristly fur, two huge curved ivory tusks, a thick dark iron plate on the forehead, a big bright blue painted armor plate over the shoulder and a wide bright blue cloth over the back |
| 독창수 | chibi lizardman spear thrower, huge lizard head with a long snout, short body leaning forward, thick long straight tail to the left. Dark moss green scales, sandy yellow belly. A long bone spear with a dripping bright yellow-green poison tip, pointing right at shoulder height. A quiver of spears on the back. Wide bright blue cloth poncho |
| 늪거미 | chibi giant swamp spider standing low on eight thick hairy legs. Big round head on the right, a huge round abdomen on the left raised up, olive brown body with moss, a wide bright blue painted stripe pattern on the abdomen. No web |
| 고대 지룡 | massive ancient wingless ground dragon on four short thick legs. Dark gray hexagonal basalt stone columns rise like a crest along the back, warm amber glow in the cracks, thick stone club tail. A wide bright blue cloth over the back and flank. No wings |
| 바위트롤 | hulking chibi rock troll, huge hunched body, small head with a very long drooping nose, long thick arms hanging to the knees with big stone fists. Warm gray stony skin with green moss. Wide bright blue cloth skirt and sash |
| 오우거 | giant chibi ogre gate breaker, huge fat round belly, small bald head with one short horn. Pale clay tan skin. Both hands hold one enormous wooden log ram with an iron band, resting on the shoulder. Wide bright blue cloth loincloth and a cloth over one shoulder |
| 하피 | chibi harpy monster in flight, **half person half bird**. Fierce grinning human-like face, wild long dark brown hair with feathers. A thick brown leather and feather tunic from neck to thighs. Two huge wings raised up and back, bright blue long feathers with sharp steel-gray blade tips, big yellow talons |
| 와이번 | chibi wyvern in flight. Big heavy horned dragon head, rusty red-brown thick scales, cream belly, two legs tucked under the body, long tail with a spiked tip. One huge bat wing raised up and back with a wide bright blue wing membrane, the far wing shows behind it. No front legs |

### 5.2 알게 된 것

- **날개의 팀 색은 동작의 문장에도 써야 한다.** 와이번의 첫 비행(831)은 날개를 내리면 붉은 겉면만 보였다. `the wing membranes stay bright blue in every frame on both sides`를 넣은 832가 맞았다.
- **동작의 순서는 바뀌어 올 수 있다.** 오우거는 내리친 다음 들어 올렸고, 거미는 거미줄을 먼저 뱉고 일어섰다. 다시 뽑지 않고 `UNITS`의 장 번호로 순서를 바꿨다.
- 하피를 `a big bird monster`라고 쓰면 독수리가 나온다.
- 그물이 펼쳐진 장, 와이번 입 앞의 불덩이가 있는 장은 쓰지 않는다. 게임이 투사체를 따로 그린다.
- 투사체 5종(그물, 창, 거미줄, 깃, 불)은 `art/monster_shots/`에 스크립트가 찍는다.

### 5.3 남은 것

- 건물은 없다. 죽는 동작은 19장에 있다. 독창수의 독, 그물에 걸린 모습도 따로 그리지 않는다.
- 가축몰이꾼(`monster_herder`)은 오크 전사와 그림이 같다.

---

## 6. 인간

유닛마다 다른 투구와 모자가 실루엣을 만듭니다. 쇠, 가죽, 참나무가 종족의 색이고 파란 천을 넓게 입습니다.
투창 민병, 장창병, 투석기, 전령, 기사, 활공기는 128×128(발과 아래 끝이 104), 나머지는 96×96(88)입니다. 활공기는 대기와 이동이 같은 시트(`_fly`)입니다.

| 유닛 | 크기 | 시드 (기준 · 대기 · 이동 · 공격) | 치는 장 | 팀 색 |
|---|---|---|---|---|
| 시민 `human_citizen` | 56×48 | 901 · 991 · 971 · 1012 | 5 | 12~13% |
| 신병 `human_recruit` | 56×44 | 902 · 992 · 972 · 952 | 4 | 11~15% |
| 투창 민병 `human_javelineer` | 72×48 | 903 · 993 · 973 · 953 | 4 | 32~34% |
| 방패병 `human_shield` | 56×48 | 904 · 994 · 974 · 954 | 3 | 25~30% |
| 장창병 `human_pike` | 92×48 | 905 · 995 · 975 · 1015 | 5 | 12~15% |
| 중쇠뇌병 `human_arbalest` | 64×48 | 906 · 996 · 976 · 956 | 4 | 16~18% |
| 투석기 `human_trebuchet` | 92×76 | 907 · 997 · 977 · 957 | 5 | 9~10% |
| 전령 `human_courier` | 76×72 | 908 · 998 · 978 · 958 | 4 | 19~22% |
| 왕국 기사 `human_knight` | 68×64 | 909 · 999 · 979 · 959 | 3 | 21% |
| 연금술사 `human_alchemist` | 56×48 | 910 · 1000 · 980 · 960 | 4 | 14~17% |
| 의무병 `human_medic` | 56×48 | 2102 · 2141 · 2131 · 2121 | 4 | 18~20% |
| 전투 마법사 `human_mage` | 56×56 | 911 · 1001 · 981 · 961 | 4 | 32~34% |
| 활공기 `human_glider` | 96×72 | 912 · 비행 982 · 962 | 3 | 24~31% |

### 6.1 기준 그림의 문장

사람은 `super-deformed chibi …, 2.5 heads tall, huge head on a small short body, full body, side view facing right`로 시작하고 `No ground shadow.`로 끝냅니다. 기계와 전령은 `whole machine`, `whole horse and rider`입니다.

| 유닛 | 문장의 핵심 |
|---|---|
| 시민 | peasant worker, short brown hair, a wide yellow straw hat. A short iron pickaxe low in front on the right. A big open wooden crate on the back. Bright blue shirt and wide bright blue apron |
| 신병 | recruit soldier, young face, a plain round iron kettle helmet with a wide brim, a short straight sword low in front, no shield. Wide bright blue tunic with a leather belt over cream padded sleeves |
| 투창 민병 | militia javelin thrower, short brown beard, a wide bright blue hood with a short shoulder cape. One long javelin pointing right at shoulder height, a leather quiver of javelins on the back. Brown leather vest, bright blue skirt |
| 방패병 | shield bearer, a square steel helmet with an open face and a bright blue plume. A huge tall rectangular tower shield as tall as the body in front on the right, painted bright blue with a steel rim. A short mace |
| 장창병 | pikeman, a pointed steel helmet with a neck guard, a mustache. Both hands hold one very long wooden pike, level at waist height, pointing right. Wide bright blue tunic |
| 중쇠뇌병 | heavy crossbow soldier, a flat steel cap over a brown leather coif. A huge heavy wooden crossbow level at chest height, pointing right. Wide bright blue padded coat, a bag of bolts on the hip |
| 투석기 | medieval field trebuchet, oak timber frame on four small thick wheels, a long throwing arm down to the left with a rope sling holding a round gray stone, a heavy iron counterweight box on the right painted bright blue. A wide bright blue banner over the frame. No people |
| 전령 | messenger rider on a slim fast reddish brown horse. A brown cap with a long white feather, a short curved saber, a leather mail bag. Wide bright blue cape and a wide bright blue cloth over the horse's back |
| 왕국 기사 | royal knight **on foot**, big broad body, full polished steel plate armor, a closed helmet with a very tall bright blue feather crest. One huge two-handed sword pointing up to the right. Bright blue tabard with a gold trim and a bright blue cape. No horse, no shield |
| 연금술사 | alchemist, round brass goggles, messy ginger hair and beard. Holds up a round flask of glowing orange potion. A backpack full of colorful bottles. Wide long bright blue coat |
| 의무병 | army field medic, calm young face. A white cloth hood and veil covering the hair. A cream white tabard over a wide bright blue long robe with wide sleeves, a brown leather satchel of small bottles on the hip. One hand holds a short wooden staff with a small glowing pale gold lantern on top |
| 전투 마법사 | battle mage, a big pointed wide-brimmed bright blue hat, a long white beard. A tall wooden staff with a glowing golden orb. Wide long bright blue robe with cream trim, a steel shoulder plate |
| 활공기 | alchemical glider flying machine in flight, a slim oak hull like a small boat, a small propeller at the tail on the left, one pilot with a leather cap and goggles. Two big bat-shaped wings of bright blue canvas on wooden ribs raised up. Round glass bombs with orange liquid under the hull |

### 6.2 알게 된 것

- **연장을 들어 올리는 동작은 연장이 보이는 자리를 써야 한다.** 시민의 첫 공격(951)은 곡괭이가 몸 뒤로 사라졌다. `the whole pickaxe is clearly visible in the air above the hat`을 넣은 1012가 맞았다.
- **찌르는 무기는 뒤로 빼는 거리를 써야 한다.** 장창병의 첫 공격(955)은 거의 제자리였다. `until the steel tip is close to the front hand`와 `a big step`을 넣은 1015가 맞았다.
- 긴 무기는 앞으로 내미는 장이 캔버스 밖으로 나간다. 기준 그림에서 장창의 자루를 8도트 줄여 창끝을 x 113에 두었다.
- 기준 그림에 섞여 온 분홍과 보라 테두리(신병, 기사)와 기사의 바닥 그림자는 동작을 뽑기 전에 손으로 고쳤다. 동작은 기준 그림을 그대로 따라간다.
- 강철은 푸르지만 팀 색으로 세지 않는다. 빨강 팀의 검, 투구, 갑옷이 쇠의 색 그대로인지 확인했다.
- 흰 궤적이 얼굴을 덮은 장(전령), 모자 위에 해가 뜬 장(마법사), 방패가 깨진 장(방패병), 불똥이 튄 장(투석기)은 쓰지 않는다.
- 투사체 6종(투창, 쇠뇌살, 돌, 플라스크, 마법, 폭탄)은 `art/human_shots/`에 스크립트가 찍는다.

### 6.3 남은 것

- 죽는 동작은 19장에 있다. 중쇠뇌병이 자리 잡은 모습과 기사의 돌격도 따로 그리지 않는다.
- 단추와 초상화는 유닛의 온몸을 줄인 것이라 30도트에서 작게 보인다. 얼굴만 잘라 쓰면 더 잘 보인다.

---

## 7. 인간 건물

밝은 돌과 참나무 벽에 큰 파란 지붕을 얹습니다. 지붕이 팀 색이고, 지붕의 모양과 앞에 놓인 물건이 건물을 구별합니다.
PixelLab **21회**(처음 10, 정면으로 다시 7, 역참 2, 왕도 2)를 썼습니다. 한 장이면 되고 동작은 없습니다.

| 건물 | 받은 캔버스 | 그림 크기 | 시드 | 팀 색 |
|---|---|---|---|---|
| 왕도 `human_capital` | 88×72 | 84×58 | 1121 | 14% |
| 숙영가 `human_quarters` | 48×48 | 38×44 | 1112 | 11% |
| 징집소 `human_muster` | 64×64 | 60×48 | 1113 | 16% |
| 연병장 `human_drill_yard` | 64×64 | 60×50 | 1114 | 33% |
| 병기 공방 `human_armory` | 64×64 | 60×56 | 1115 | 20% |
| 역참 `human_post` | 64×64 | 58×46 | 1126 | 37% |
| 왕립 학술원 `human_academy` | 64×64 | 58×57 | 1107 | 31% |
| 마정석 정제소 `human_refinery` | 48×48 | 44×39 | 1118 | 33% |
| 대장간 `human_smithy` | 48×48 | 40×39 | 1119 | 25% |
| 연구탑 `human_spire` | 40×60 | 26×58 | 1110 | 22% |

### 7.1 만드는 방법

1. **그림**: Pixen, `side · south`, Single color outline, Medium detail, 배경 제거. 학술원과 연구탑만 `low top-down`으로 뽑았다.
2. `art/human_buildings/<건물>_raw.png`로 저장한다.
3. **`py scripts/building_sheets.py [건물]`** 이 풀밭과 받침을 지우고, 잘린 아래에 외곽선을 넣고, 그림에 꼭 맞게 자르고, 16색 파랑 팀과 빨강 팀을 만든다. 자를 줄은 스크립트의 `BUILDINGS`에 건물마다 적는다.
4. `data/animations.json`의 `building.<건물>.<팀>`에 그림의 두 배 크기를 적는다. `anchorX`는 폭의 절반이다. `anchorY`는 `높이 − 바닥`이고 바닥은 3×3과 왕도가 36, 2×2가 24, 연구탑이 28이다.
   `command.build.<건물>`과 `data/buildings.json`의 `portrait`는 파랑 팀 그림을 가리킨다.

**높이의 한계**: 체력 막대는 건물의 자리에서 위로 91~98에 고정되어 있다. `anchorY`가 90을 넘으면 지붕이 막대를 가린다.

### 7.2 문장

`chibi medieval …, straight front elevation, flat facade facing the viewer, level horizontal base, only the front wall is visible.`로 시작하고 `Not isometric. No ground, no grass, no shadow, no people.`로 끝냅니다. 왕도, 연병장, 정제소에는 `only the front wall is visible`이 없습니다.

| 건물 | 문장의 핵심 |
|---|---|
| 왕도 | royal castle, very wide and massive. A wide wall of light warm gray stone with battlements, four thick round towers in one row, each with a wide bright blue cone roof, a tall square keep in the middle behind the wall with a big bright blue roof, a big oak gate, a bright blue banner with a gold crown |
| 숙영가 | house. Oak timber frame with cream plaster on a low gray stone base, a very big steep bright blue shingle roof as a wide triangle gable, a small stone chimney, two small windows with warm yellow light |
| 징집소 | barracks. Light warm gray stone hall with battlements and two short square corner towers with bright blue roofs, a wide oak double gate, two round wooden shields, two crossed swords over the gate |
| 연병장 | training hall. A wide open oak timber barn, a big wide bright blue shingle roof on three thick posts, a big round straw archery target on the left, a straw training dummy with a wooden shield on the right |
| 병기 공방 | siege workshop. Tall wide oak timber hall on a gray stone base, a big bright blue shingle roof, one big wooden spoked wheel inside a huge open gate, a big iron gear on the wall, a wooden crane arm with an iron hook |
| 역참 | horse stable. Oak timber with cream plaster, a big wide bright blue shingle roof with a round golden horseshoe sign, one very wide open stall with a big chestnut brown horse head looking out, a stack of yellow hay |
| 왕립 학술원 | royal academy. Light cream stone hall with a tall bell tower in the middle, a golden bell, bright blue pointed roofs on the tower and both wings, a big round golden window. No cross |
| 마정석 정제소 | crystal refinery. Two thick oak posts carry a wide bright blue shingle roof, a low wide gray stone basin with a big cluster of glowing violet crystals, an iron pulley with a chain |
| 대장간 | blacksmith forge. Small gray stone building with a bright blue shingle roof and one big thick chimney on the right, a wide round arch with a glowing orange furnace fire, a black iron anvil |
| 연구탑 | mage tower, one whole tall slim building. Round tower of light warm gray stone, a wide wooden balcony near the top, a tall pointed bright blue roof with a glowing golden orb, a long bright blue banner with a gold star |

### 7.3 알게 된 것

- **`front view seen slightly from above`는 비스듬한 집을 준다.** 처음 10장은 정면과 비스듬한 집이 섞였다. `straight front elevation … Not isometric`과 `view: side`로 바꾸자 모두 정면이 되었다.
- **`No ground, no grass`는 자주 지켜지지 않는다.** 다시 뽑지 말고 스크립트로 자른다.
- 정제소의 돌은 푸른 회색이라 빨강 팀에서 붉어졌고, 결정은 지맥보다 분홍이었다. 깃발에 섞인 초록 실과 함께 `touched()`에서 고친다.
- 왕도의 첫 그림(1101)은 다른 3×3 건물과 폭이 같아 본진으로 보이지 않았다. 캔버스를 넓혀 다시 뽑았다.
- 그림 아래나 옆에 빈 줄이 있으면 초상화가 작고 치우쳐 보인다. 그래서 꼭 맞게 자른다.

### 7.4 남은 것

- `연구 건물` 단추(`command.research_menu`)는 아직 빌린 그림이다. UI와 함께 바꾼다.

---

## 8. 드워프 건물

어두운 갈색 돌, 검은 쇠, 구리에 파란 쇠 지붕을 얹습니다. 인간보다 낮고 넓으며, 기계와 불이 건물을 구별합니다.
PixelLab **12회**(처음 10, 공학 연구소 2)를 썼습니다. 만드는 방법은 7.1과 같습니다. `anchorY`의 바닥은 3×3과 산중 성문이 36, 2×2가 24, 공학 연구소가 28입니다.

| 건물 | 받은 캔버스 | 그림 크기 | 시드 | 팀 색 |
|---|---|---|---|---|
| 산중 성문 `dwarf_mountain_gate` | 88×64 | 84×49 | 1201 | 23% |
| 광부 숙소 `dwarf_miner_lodge` | 48×48 | 40×31 | 1202 | 32% |
| 성문 수비대 `dwarf_gate_guard` | 64×64 | 64×39 | 1203 | 20% |
| 증기 시추기 `dwarf_steam_drill` | 48×52 | 44×46 | 1204 | 20% |
| 주조소 `dwarf_foundry` | 64×64 | 58×53 | 1205 | 17% |
| 장비 교환대 `dwarf_refit_bay` | 64×64 | 60×50 | 1206 | 14% |
| 룬 대장간 `dwarf_rune_forge` | 48×48 | 42×34 | 1207 | 23% |
| 고압 보일러실 `dwarf_boiler_house` | 64×64 | 62×57 | 1208 | 14% |
| 비행선 부두 `dwarf_airship_dock` | 64×64 | 52×58 | 1209 | 20% |
| 공학 연구소 `dwarf_engineering_lab` | 44×60 | 44×58 | 1220 | 17% |

### 8.1 문장

처음과 끝은 7.2와 같습니다. 벽은 모두 `heavy dark brown-gray stone blocks`, 지붕은 `bright blue metal`입니다.

| 건물 | 문장의 핵심 |
|---|---|
| 산중 성문 | mountain fortress gate, very wide and massive. One giant round iron vault door with copper gears, two thick square towers with wide flat blue roofs, a wide blue roof over the gate, two blue banners with a gold hammer |
| 광부 숙소 | miner lodge. Small low wide house, a very big low round barrel roof of blue metal plates with copper rivets, a small round wooden door, crossed pickaxes over the door |
| 성문 수비대 | guard barracks. Low broad bunker with sloped walls, a wide flat blue roof with copper trim, a black iron gate, one big square blue steel shield with a gold hammer, a brass gun barrel on each side |
| 증기 시추기 | steam drill rig. Two thick black iron legs carry a wide blue roof, a big copper steam cylinder with a large steel spiral drill bit pointing down into a cluster of glowing violet crystals |
| 주조소 | iron foundry. Broad low factory hall, two thick black iron chimneys, a huge wide arch where a big iron ladle pours glowing orange molten metal. No smoke |
| 장비 교환대 | tank garage. A frame of black iron beams, one very wide open garage door, a short cannon barrel on an iron chain from a copper crane, a big steel wrench sign on the roof, yellow and black stripes |
| 룬 대장간 | rune forge. Small sturdy building, a big black iron anvil in the open arch, a tall standing stone left and right with glowing amber carved runes |
| 고압 보일러실 | boiler house. One huge round shiny copper steam boiler with a furnace door and orange fire, two shorter copper tanks, a brass pressure gauge, a blue metal dome and blue caps. No smoke |
| 비행선 부두 | airship dock. A low stone hall with a black iron hangar door, on the roof a big round blue airship balloon with copper bands moored between two short iron masts |
| 공학 연구소 | observatory. Tall narrow wall, a wide blue metal half dome with copper ribs, a big brass telescope sticks out to the upper right, one big round copper gear on the wall. Not isometric, no side wall |

### 8.2 알게 된 것

- **`tower`는 정면을 부탁해도 비스듬히 나온다.** 공학 연구소의 첫 그림(1210)이 그랬다. `Tall narrow wall`과 `no side wall`로 바꾸자 정면이 되었다.
- 마정석의 가장 밝은 보라는 팀의 밝은 파랑으로 세어져 빨강 팀에서 결정이 분홍이 되었다. `building_sheets.py`의 `CRYSTAL`은 더 붉은 빛의 보라를 쓴다. 인간 정제소도 같은 잘못이 있어 다시 만들었다.

### 8.3 남은 것

- 짓는 중과 무너진 그림은 18장에 있다.

---

## 9. 요정족 건물

밝은 크림색 나무와 돌에 파란 잎을 얹고 금빛 등불을 답니다. 잎이 팀 색입니다. 나무와 숲이지만 초록은 쓰지 않습니다. 풀밭에 묻히고, 받침을 지우는 스크립트가 초록을 풀로 압니다.
PixelLab **10회**이고 다시 뽑은 것은 없습니다. 만드는 방법은 7.1과 같습니다. `anchorY`의 바닥은 3×3과 세계수 전당이 36, 2×2가 24, 결합 고리와 정령 성소가 28입니다.

| 건물 | 받은 캔버스 | 그림 크기 | 시드 | 팀 색 |
|---|---|---|---|---|
| 세계수 전당 `fae_world_tree` | 88×64 | 78×62 | 1301 | 46% |
| 공명석 `fae_resonance_stone` | 48×48 | 40×36 | 1302 | 37% |
| 마력 옹달샘 `fae_mana_spring` | 48×48 | 40×34 | 1303 | 39% |
| 달그늘 초소 `fae_moon_post` | 64×64 | 62×59 | 1304 | 27% |
| 꽃등 정원 `fae_lantern_garden` | 64×64 | 54×49 | 1305 | 27% |
| 원소 우물 `fae_element_well` | 64×64 | 62×57 | 1306 | 27% |
| 결합 고리 `fae_binding_ring` | 44×56 | 44×47 | 1307 | 19% |
| 순환 제단 `fae_cycle_altar` | 64×64 | 58×57 | 1308 | 38% |
| 생명의 나무 `fae_life_tree` | 48×48 | 42×44 | 1309 | 59% |
| 정령 성소 `fae_spirit_shrine` | 44×60 | 42×55 | 1310 | 38% |

### 9.1 문장

처음은 `chibi …, straight front elevation, flat front facing the viewer, symmetrical, level horizontal base.`이고 끝은 `Not isometric. No ground, no grass, no green, no shadow, no people.`입니다.

| 건물 | 문장의 핵심 |
|---|---|
| 세계수 전당 | elven great world tree hall, very wide and massive. One huge thick ancient trunk with pale cream bark and wide spreading roots, a tall round-arched golden door, a very wide dense crown of bright blue leaves in three big round clumps, hanging golden lanterns. All leaves are bright blue |
| 공명석 | resonance stone. One big smooth oval standing stone of pale cream rock with a glowing bright blue spiral, held by two curved wooden roots, a wide collar of bright blue leaves at the foot, two golden bells |
| 마력 옹달샘 | crystal spring shrine. Two curved pale trunks grow into an arch, a wide thick roof of bright blue leaves, a low cream stone basin with a cluster of tall glowing violet crystals, two golden lanterns |
| 달그늘 초소 | archer lodge. Wide graceful hall of pale cream wood, a big sweeping bright blue leaf-shaped roof with upturned tips, a large silver crescent moon, a big golden longbow left and right of the door |
| 꽃등 정원 | fairy lantern garden house. One big fat mushroom house with a wide round bright blue cap with cream dots, a smaller blue mushroom on each side, four big glowing golden paper lanterns |
| 원소 우물 | elemental well temple. A wide round well of cream stone with swirling white light rising, four carved pillars with one orange flame, one brown rock, one white cloud swirl and one bright blue water drop, a wide bright blue leaf roof |
| 결합 고리 | magic ring gate. One big upright round ring of thick braided pale wood with golden bands, bright blue leaves all around, a swirling glowing golden light inside, a low stone step |
| 순환 제단 | altar of the seasons. A wide stepped altar of cream stone, a big round golden sun and moon disc, two pillars that carry a wide arch of dense bright blue leaves, two long bright blue banners, golden candles |
| 생명의 나무 | small tree of life. A short thick twisted pale trunk with a glowing golden heart-shaped hollow, one big round dense crown of bright blue leaves with many round golden fruits |
| 정령 성소 | spirit shrine, one whole tall slim building. A tall pointed bright blue leaf roof with upturned tips, an open round window with one big white and golden spirit flame, a long bright blue banner with a gold leaf |

### 9.2 스크립트가 고친 것

- 원소 우물의 물방울과 김은 푸른색이라 빨강 팀에서 붉어졌다. 물방울은 청록(`WATER`), 김은 흰색으로 바꾼다. 불과 물이 두 팀에서 모두 구별된다.
- 순환 제단의 달도 같은 까닭으로 흰색이 된다.
- 생명의 나무는 외곽선 없이 나와서 가장자리 한 도트를 외곽선 색으로 바꾼다.

### 9.3 남은 것

- 짓는 중과 무너진 그림은 18장에 있다.

---

## 10. 몬스터 건물

짐승의 뼈와 엄니, 거친 통나무와 바위에 파란 가죽을 씌웁니다. 가죽이 팀 색입니다. 건물마다 큰 물건 하나(짐승의 입, 알, 고치, 용의 머리뼈)가 실루엣을 만듭니다.
PixelLab **12회**(처음 10, 늪 웅덩이 2)를 썼습니다. 만드는 방법은 7.1과 같습니다. `anchorY`의 바닥은 3×3과 우두머리 굴이 36, 2×2가 24, 고대 용의 제단이 28입니다.

| 건물 | 받은 캔버스 | 그림 크기 | 시드 | 팀 색 |
|---|---|---|---|---|
| 우두머리 굴 `monster_den` | 88×64 | 86×54 | 1401 | 34% |
| 먹이 저장굴 `monster_larder` | 48×48 | 44×39 | 1402 | 14% |
| 사냥터 `monster_hunting_ground` | 64×64 | 60×39 | 1403 | 37% |
| 야수 소굴 `monster_beast_lair` | 64×64 | 60×51 | 1404 | 15% |
| 늪 웅덩이 `monster_mire` | 64×64 | 62×51 | 1421 | 39% |
| 바위 둥지 `monster_rock_nest` | 64×64 | 60×54 | 1406 | 12% |
| 바람 절벽 `monster_wind_cliff` | 64×64 | 52×58 | 1407 | 17% |
| 결정 채굴굴 `monster_crystal_pit` | 48×48 | 44×35 | 1408 | 31% |
| 진화 둥지 `monster_evolution_nest` | 48×48 | 44×42 | 1409 | 23% |
| 고대 용의 제단 `monster_dragon_altar` | 44×60 | 30×57 | 1410 | 11% |

### 10.1 문장

처음과 끝은 9.1과 같습니다.

| 건물 | 문장의 핵심 |
|---|---|
| 우두머리 굴 | monster chieftain den, very wide and massive. A huge wide war tent of thick bright blue hide stretched over giant curved ivory rib bones and logs, a giant horned beast skull over the dark entrance, two smaller tents left and right, two torches, two tattered banners |
| 먹이 저장굴 | monster food larder. A small low burrow of rocks and logs, a big wide bright blue hide roof held by crossed bones, smoked hams and fish on a wooden rack, a big clay pot |
| 사냥터 | monster hunting camp. A wide open hall of rough brown logs, a big slanted bright blue hide roof, crossed bone spears over the entrance, a stretched fur hide on a frame, a rope net with stone weights |
| 야수 소굴 | monster beast lair. A wide rough brown rock cave whose entrance is a giant open wolf-like beast mouth with huge ivory fangs, a big bright blue hide cover draped over the top, thick bones in front |
| 늪 웅덩이 | swamp poison den. A wide low hut of dark crooked planks, a very big drooping bright blue reed roof like a mushroom cap, white spider webs left and right, a black iron cauldron with bubbling yellow poison in the open door. Not isometric, no side wall, no floor |
| 바위 둥지 | giant rock nest. A massive pile of huge warm gray boulders with pointed stone columns like a crown, a dark gate with glowing orange lava cracks, two very big cream dragon eggs on top, a long bright blue cloth with a white claw mark on each side |
| 바람 절벽 | wind cliff roost. A tall rugged brown rock pillar with ledges, a big round nest of branches with bright blue feathers on top, long ragged bright blue streamers blowing in the wind. No birds |
| 결정 채굴굴 | monster crystal digging pit. Two huge curved ivory tusks carry a wide bright blue hide awning, a big cluster of tall glowing violet crystals breaks out of brown rocks, a wooden bucket on a rope |
| 진화 둥지 | monster evolution nest. One big round glowing amber cocoon egg with a curled beast shadow inside, held by thick curved ivory rib claws, a collar of bright blue hide around the base and over the top |
| 고대 용의 제단 | ancient dragon altar, one whole tall narrow monument. A giant ivory dragon skull with long horns on a dark gray totem pillar, an orange fire in the jaws, a long bright blue banner with a gold claw mark |

### 10.2 알게 된 것

- `hut on stilts`는 비스듬한 집을 준다. 늪 웅덩이의 첫 그림(1405)이 그랬다.
- 풀의 외곽선을 지우는 규칙이 어두운 입구까지 지워 구멍을 냈다. 이제 둘레가 모두 건물인 어두운 도트는 남긴다. 다른 세 종족의 그림은 바이트까지 그대로다.
- 먹이 저장굴의 생선은 푸른색이라 빨강 팀에서 붉어져 회색으로 바꾼다.

### 10.3 남은 것

- 짓는 중과 무너진 그림은 18장에 있다.

---

## 11. 금광과 지형

PixelLab **47회**(금 16, 물가 타일 1, 땅과 물 무늬 30)를 썼습니다. `scripts/terrain_sheets.py`가 `art/terrain/*_raw.png`에서 게임이 읽는 그림을 만듭니다.

| 그림 | 도구 | 받은 크기 | 시드 또는 id | 문장의 핵심 |
|---|---|---|---|---|
| 땅 `ground` | `create_texture` | 64×64 | 시드 없음 | short meadow grass seen from above, calm and very low contrast, small scattered tufts, a few tiny lighter patches. 색 `#9CB850 #92B04E #A7BD55 #87A64C` |
| 물 `water` | `create_texture` | 64×64 | 시드 없음 | calm teal lake water, mostly one flat color, a few small thin horizontal wave lines far apart. 색 `#46A9A6 #3F9F9E #5BB9B3 #7CCDC4` |
| 물가 `shore` -> `grass_block` | `create_topdown_tileset` standard, 32px, `transition_size` 0.25 | 128×128 | `1c1f1c31` | short brown earth bank with small gray stones and white foam at the water |
| 금광 6 | Pixen | 36×32 | 1511 | big round heap of many large chunky lemon yellow gold nuggets with a few small brown rocks at the bottom |
| 금광 5 | Pixen | 36×32 | 1512 | 위와 같음 |
| 금광 4 | Pixen | 32×32 | 1531 | low pile of four chunky nuggets with two small brown rocks |
| 금광 3 | Pixen | 28×28 | 1523 | small pile of three chunky nuggets, one on top of two |
| 금광 2 | Pixen | 20×20 | 1533 | a big and a small nugget next to each other, and one small brown rock |
| 금광 1 | Pixen | 16×16 | 1525 | one chunky nugget with one small brown rock beside it |

### 11.1 알게 된 것

- 땅의 바탕색은 예전 땅과 같은 `#9CB850`이다. 유닛과 건물의 색을 그 위에서 골랐기 때문이다. 물도 청록이라 팀의 파랑과 섞이지 않는다.
- 땅과 물은 게임이 원래 크기로 그리므로 스크립트가 도트를 두 배로 키워 저장한다. 금은 게임이 두 배로 그린다.
- 맵 한 칸은 도트 8개다. 받은 물가의 둑은 12개까지 되어, 스크립트가 여섯 줄 이하로 줄이고 바깥 모서리를 둥글린다.
- 물이 대각선으로만 닿은 칸은 둑이 비었다. `grass_block`의 오른쪽 2×2 타일에 네 모서리 조각을 두고 `SceneRenderer`가 그린다.
- 금은 `gold ore`라고 하면 주황색 용암처럼 나온다. `lemon yellow`, `pure yellow metal`이 맞는다. `view: low top-down`은 받침을 붙인다.

### 11.2 남은 것

- 물은 움직이지 않는다. 다른 땅과 나무, 바위는 20장에 있다.
- 땅 위의 격자선은 디버그용으로 늘 그려진다(`SceneRenderer::gridLines`).

---

## 12. 언데드 유닛

뼈와 회색 살, 낡은 천입니다. 누런 뼈가 종족의 색이고, 해진 파란 천(후드, 망토, 깃발, 날개막)이 팀 색입니다.
투창수, 구울, 거수, 투척기, 결투사, 박쥐 떼, 백작은 128×128(발이 104), 나머지는 96×96(88)입니다. 박쥐 떼와 백작은 대기와 이동이 같은 시트(`_fly`)입니다.
PixelLab **53회**입니다. 수습차는 공격이 없어서 `attack` 항목이 대기 시트를 가리킵니다.

| 유닛 | 크기 | 시드 (기준 · 대기 · 이동 · 공격) | 치는 장 | 팀 색 |
|---|---|---|---|---|
| 묘지기 `undead_digger` | 56×48 | 1101 · 1241 · 1221 · 1201 | 5 | 13~15% |
| 뼈 짐꾼 `undead_laborer` | 56×48 | 2112(고치기 2161, 2162) · 2172 · 2132 · 2122 | 5 | 18~19% |
| 시체 수습차 `undead_cart` | 72×56 | 1102 · 1242 · 1222 · 없음 | 없음 | 18% |
| 해골 방패수 `undead_bones` | 56×48 | 1103 · 1243 · 1223 · 1203 | 4 | 18~20% |
| 뼈투창수 `undead_dart` | 72×48 | 1104 · 1244 · 1224 · 1264 | 5 | 34~38% |
| 구울 `undead_ghoul` | 60×44 | 1105 · 1245 · 1225 · 1205 | 5 | 14~15% |
| 장송사 `undead_cantor` | 56×56 | 1106 · 1246 · 1226 · 1206 | 5 | 17~18% |
| 잔해병 `undead_echo` | 56×48 | 1107 · 1247 · 1227 · 1267 | 5 | 14~15% |
| 봉합 거수 `undead_giant` | 72×68 | 1108 · 1248 · 1228 · 1208 | 4 | 13~15% |
| 납골 투척기 `undead_ossuary` | 92×76 | 1109 · 1249 · 1229 · 1209 | 4 | 17~19% |
| 뱀파이어 결투사 `undead_duelist` | 64×48 | 1110 · 1250 · 1230 · 1210 | 5 | 21~26% |
| 정찰 박쥐 떼 `undead_bats` | 72×60 | 1121 · 비행 1231 · 1211 | 4 | 29~31% |
| 밤날개 백작 `undead_nightcount` | 96×76 | 1112 · 비행 1232 · 1212 | 4 | 20~23% |

### 12.1 기준 그림의 문장

앞뒤 문장은 6.1과 같습니다.

| 유닛 | 문장의 핵심 |
|---|---|
| 묘지기 | undead gravekeeper worker, pale gray skin, white hair, a crooked brown wide-brimmed hat. A rusty shovel, an open coffin-shaped crate on the back. Bright blue ragged shirt and apron |
| 뼈 짐꾼 | skeleton porter, small hunched body, a big bare skull and a glowing pale green eye socket, no hat, no armor. A big open empty basket on the back. A small rusty pickaxe low in front. A wide ragged bright blue sash and skirt. 고치기: a wide bright blue cloth band around the lower half of the basket, a thick bright blue scarf around the neck |
| 시체 수습차 | corpse cart, two wooden wheels, a horned animal skull in front, bone shafts, a heap of bones under a wide bright blue cloth, a rusty lantern |
| 해골 방패수 | skeleton soldier, a dented rusty helmet, a short rusty sword, a round shield of bones painted bright blue, blue skirt and scarf |
| 뼈투창수 | skeleton javelin thrower, bright blue ragged hood and cape, a bone javelin at shoulder height, a bundle on the back |
| 구울 | ghoul, gray-green skin, bald, yellow eyes, long claws, crouching, blue waist cloth and scarf |
| 장송사 | dirge singer, a tall black pointed hood with bone trim, a crooked bone staff with a bronze bell, bright blue robe with purple trim |
| 잔해병 | broken skeleton, a green ghost flame on the skull, a bone club, blue burial cloth |
| 봉합 거수 | stitched giant, patches of skin, one yellow eye, one huge fist, an iron hook for the other hand, blue skirt and sash |
| 납골 투척기 | bone catapult, a rib frame on four wheels, an arm made of a spine with a skull, a stone coffin as counterweight, a tattered blue banner |
| 뱀파이어 결투사 | vampire duelist, black hair, a tall-collared bright blue cape with red lining, a rapier, a black vest |
| 정찰 박쥐 떼 | four separate small bats of the same size in a diamond group, bright blue wing membranes |
| 밤날개 백작 | vampire count in flight, silver hair, a golden crown, a black coat with gold trim, a red magic ball in the hand, two huge bat wings with bright blue membranes |

### 12.2 알게 된 것

- **떼는 수와 크기를 써야 한다.** `a tight flock`은 뚱뚱한 박쥐 한 마리가 되었다(1111). `four separate small bats of the same size`가 맞았다.
- **날개막의 색은 동작의 문장에도 쓴다.** `the wing membranes stay bright blue in every frame`을 넣은 네 동작은 모두 한 번에 되었다.
- **던지는 무기는 끝이 향하는 쪽을 쓴다.** 투창수의 첫 공격(1204)은 창이 뒤를 향했다. `the white tip always points to the right`를 넣은 1264가 맞았다.
- **손이 무기를 쥐고 있다고 쓴다.** 잔해병의 첫 공격(1207)은 몽둥이가 팔에서 떨어져 떠 있었다. `the hand always grips the club`을 넣은 1267이 맞았다.
- 노란 궤적이 있는 장(구울, 장송사, 거수)과 번진 장(잔해병, 투척기, 백작)은 쓰지 않는다. 어느 장을 쓰는지는 `UNITS`에 있다.
- 묘지기의 짐은 등에 선 관의 위로 나온다(`BASKETS`).
- **뼈만 있는 몸은 팀 색이 모자란다.** 뼈 짐꾼의 첫 그림은 6%라 편이 보이지 않았다. 바구니의 띠와 목도리를 고치기 두 번에서 하나씩 가져와 18%가 되었다.
- **빛나는 눈은 달릴 때 번진다.** `no glow trail`을 써도 네 장에 한 번 터졌다. 스크립트가 기준 그림의 얼굴을 해골 자리에 다시 붙인다(`with_steady_eye`). 곡괭이의 궤적과 불똥은 `without_trail`이 지운다.
- 투사체 5종(뼈투창, 종소리, 해골, 박쥐의 소리, 피)은 `art/undead_shots/`에 스크립트가 찍는다. 던진 해골은 투척기 손에 있던 것과 크기가 비슷해야 같은 것으로 보인다.

### 12.3 남은 것

- 유해의 그림은 없다. 죽는 동작은 19장에 있다.

---

## 13. 언데드 건물

검은 돌과 상아색 뼈에 파란 기와와 해진 천을 얹습니다. 지붕이 팀 색입니다. 건물마다 큰 물건 하나(종, 쇠사슬로 묶은 문, 갈비뼈, 해골 화로)가 실루엣을 만듭니다.
PixelLab **9회**이고 다시 뽑은 것은 없습니다. 만드는 방법은 7.1과 같습니다. `anchorY`의 바닥은 3×3과 검은 종루가 36, 2×2가 24, 사령 연구소가 28입니다.

| 건물 | 받은 캔버스 | 그림 크기 | 시드 | 팀 색 |
|---|---|---|---|---|
| 검은 종루 `undead_belfry` | 88×64 | 82×61 | 1601 | 24% |
| 봉인묘 `undead_sealed_tomb` | 48×48 | 44×40 | 1602 | 15% |
| 영혼 추출정 `undead_soul_well` | 48×48 | 40×39 | 1603 | 28% |
| 무덤가 `undead_graveyard` | 64×64 | 60×42 | 1604 | 28% |
| 장송 예배당 `undead_dirge_chapel` | 64×64 | 62×57 | 1605 | 20% |
| 접골소 `undead_bone_setter` | 64×64 | 60×54 | 1606 | 28% |
| 붉은 저택 `undead_red_manor` | 64×64 | 62×57 | 1607 | 23% |
| 뼈 제련소 `undead_bone_smeltery` | 48×48 | 38×38 | 1608 | 24% |
| 사령 연구소 `undead_necro_lab` | 44×60 | 32×59 | 1609 | 23% |

### 13.1 문장

처음과 끝은 9.1과 같습니다.

| 건물 | 문장의 핵심 |
|---|---|
| 검은 종루 | undead black belfry fortress, very wide and massive. A thick central bell tower of dark gray stone with a huge bronze bell in an open arch, a wide pointed bright blue slate roof, two wide lower wings with pointed bright blue roofs, big ivory rib bones as buttresses, a big ivory skull above the gate, two long tattered banners |
| 봉인묘 | sealed stone tomb, small and low. A small mausoleum of light gray stone, a wide bright blue slate gable roof, a heavy round stone door closed with crossed rusty iron chains and a gold seal, a small ivory skull on the gable, two candles |
| 영혼 추출정 | soul well. A round well of dark gray stone filled with a big cluster of tall glowing violet crystals, two curved ivory rib bones carry a wide bright blue tattered cloth roof, a small ivory skull on the front |
| 무덤가 | graveyard crypt, wide and low. A wide crypt house of gray stone with a wide bright blue slate roof, a dark open pointed doorway with stairs, big round tombstones and a stone cross, a rusty iron fence, a bony hand reaching up |
| 장송 예배당 | dirge chapel. A gothic chapel of black stone with ivory bone trim, a steep wide bright blue slate roof, a big round purple rose window, a tall black pointed door, many lit candles, two long bright blue banners |
| 접골소 | bone workshop. A wide open hall whose frame is a giant ivory rib cage, a big bright blue patched hide cover over the top, a giant spine as the roof ridge, a wooden work bench with a half built bone wheel, hanging iron hooks, heaps of skulls and bones |
| 붉은 저택 | vampire manor. An elegant gothic manor with dark crimson red brick walls and black timber, a wide steep bright blue slate mansard roof with two small pointed corner towers, tall glowing yellow pointed windows, a black double door with gold trim |
| 뼈 제련소 | bone smeltery, small and low. A squat furnace of dark gray brick shaped like a giant ivory skull, an orange fire glows in its open jaws, a wide bright blue slate roof with a short brick chimney, a small anvil and a heap of bones |
| 사령 연구소 | necromancer laboratory tower, one whole tall slim building. Dark gray stone with ivory rib bones along its edges, a tall pointed bright blue slate roof with a small ivory skull on the tip, a big round window with a glowing purple light, shelves with colorful potion jars, a long bright blue banner with a white skull |

### 13.2 스크립트가 고친 것

- 붉은 저택의 밝은 진홍 벽은 빨강 팀의 천으로 보일 수 있어 벽돌색으로 바꾼다. 어두운 벽은 그대로다.
- 사령 연구소의 초록 병은 풀이 아니다. `BUILDINGS`의 `grass`를 `None`으로 적으면 초록을 지우지 않는다.
- 영혼 추출정의 결정은 다른 종족의 정제소처럼 게임의 마정석 색으로 바꾼다.

### 13.3 남은 것

- 짓는 중과 무너진 그림은 18장에 있다.

---

## 14. 마족 유닛

숯빛 살과 상아색 뿔, 주황 불빛입니다. 셋은 마족이 아니라 수인(늑대, 곰, 매)이라 제 털 색을 지닙니다. 파란 옷과 날개막, 방패가 팀 색입니다.
쇄도자, 성벽포식자, 검은 태양, 늑대, 곰, 가오리, 매는 128×128(발이 104), 나머지는 96×96(88)입니다. 가오리와 매는 대기와 이동이 같은 시트(`_fly`)입니다.
PixelLab **68회**입니다(만들기 15, 고치기 6, 동작 47).

| 유닛 | 받은 캔버스 | 시드 (기준 · 대기 · 이동 · 공격) | 치는 장 | 팀 색 |
|---|---|---|---|---|
| 봉인공 `demon_scribe` | 56×48 | 1701 · 1841 · 1821 · 1801 | 5 | 16~19% |
| 사슬병 `demon_chain` | 56×48 | 1702 · 1842 · 1822 · 1862 | 4 | 12~16% |
| 균열궁수 `demon_riftbow` | 64×48 | 1703 · 1843 · 1823 · 1803 | 5 | 31~34% |
| 쇄도자 `demon_lancer` | 84×52 | 1704 · 1844 · 1824 · 1804 | 4 | 21~24% |
| 속박관 `demon_binder` | 56×56 | 1705 · 1845 · 1825 · 1805 | 5 | 20~22% |
| 성벽포식자 `demon_maw` | 84×64 | 1706, 고침 1738 · 1906 · 1896 · 1886 | 4 | 27~28% |
| 재폭풍 가오리 `demon_ashray` | 96×72 | 1707, 고침 1731 · 비행 1827 · 1807 | 4 | 24~25% |
| 검은 태양 `demon_eclipse` | 76×76 | 1722 · 1848 · 1828 · 1808 | 4 | 9~12% |
| 늑대 수인 추적자 `demon_wolfkin` | 60×48 | 1709 · 1849 · 1829 · 1809 | 4 | 16~17% |
| 곰 수인 문지기 `demon_bearkin` | 72×64 | 1710, 고침 1737 · 1900 · 1890 · 1880 | 4 | 36~38% |
| 매 수인 척후대 `demon_hawkkin` | 72×64 | 1711 · 비행 1831 · 1811 | 4 | 20~20% |

### 14.1 기준 그림의 문장

앞뒤 문장은 6.1과 같습니다.

| 유닛 | 문장의 핵심 |
|---|---|
| 봉인공 | demon seal scribe worker. Charcoal gray skin, two short curled ivory horns, small glowing orange eyes, round brass glasses. A small iron hammer low in front, a big open black iron box on the back. Wide bright blue robe and apron with gold trim |
| 사슬병 | demon chain soldier. A closed black iron helmet with two ivory bull horns and glowing orange eye slits, black iron armor. A big round black iron shield with a bright blue painted face, a short thick iron chain with a spiky ball. Wide bright blue skirt and scarf |
| 균열궁수 | demon archer. Charcoal gray skin, long pointed ears, one long horn swept back, glowing orange eyes. A big curved black bow with glowing orange cracks, no arrow on it, a quiver. Wide bright blue hooded short cape and skirt |
| 쇄도자 | demon charger with a lance, lean body with black goat legs and hooves. Two long ivory horns pointing forward, a wild mane of orange fire. Both hands hold one long black iron lance level at waist height, pointing right. Bright blue tattered half cape and waist cloth |
| 속박관 | demon binding warlock. A white bone mask with one glowing orange eye, tall ivory antler horns. One hand stretched out with a small floating ring of glowing orange runes, black iron chains around the arms. Very wide long bright blue robe with gold trim and a high collar |
| 성벽포식자 | wall eater demon beast, a huge fat four-legged monster with a gigantic open mouth full of big blunt ivory teeth that takes half of the body. Charcoal gray rocky hide with glowing orange cracks, two thick ivory horns, short thick legs. A bright blue saddle cloth with gold trim |
| 재폭풍 가오리 | flying demon manta ray, one single creature in flight. A flat charcoal gray body with glowing orange cracks, two very big wide wing fins raised up with bright blue membranes, a long thin tail with an ember at the tip |
| 검은 태양 | demon king, big broad body. A closed black iron helmet with glowing orange eye slits and two very big curved ivory horns, no hat. Black armor with gold trim. One clawed hand holds a small black ball with an orange rim. Very wide long bright blue cape and tabard |
| 늑대 수인 | wolf beastkin hunter, a wolf person standing on two legs. Light gray and white fur, yellow eyes, a big bushy tail, crouching ready to run. Wide bright blue scarf and loincloth, brown leather straps |
| 곰 수인 | bear beastkin gatekeeper, a big fat brown bear person standing on two legs. Warm brown fur with a cream muzzle, a black iron ring collar, a huge black iron door plate as a shield. Bright blue tabard and shoulder cloth with gold trim |
| 매 수인 | hawk beastkin scout, one hawk person in flight. Huge tan and white hawk head with a hooked yellow beak, two big wings raised up with bright blue feathers, yellow bird feet. A short throwing knife in the right hand. Bright blue scarf |

고친 문장 셋입니다.

- 성벽포식자(1738): `The small blue saddle cloth becomes a wider bright blue horse blanket with a gold hem: it covers the back from the neck to the tail and hangs down only to the middle of the belly. All four gray legs with the orange cracks stay fully visible below it.`
- 곰(1737): `Dress the bear in a long wide bright blue tabard with a gold hem that covers the whole belly and hips down to the knees. Paint a bright blue panel with a gold rim on the black iron shield.`
- 가오리(1731): `Give the ray an evil demon face: angry narrow glowing orange eyes with dark brows, a wide jaw full of sharp ivory teeth, two long ivory horns pointing forward instead of the orange ears.`

### 14.2 알게 된 것

- **팀 색의 넓이는 동작을 뽑기 전에 잰다.** 성벽포식자는 5%, 곰은 7%뿐이라 편을 알아볼 수 없었다. 천을 넓혀 고치고 동작을 모두 다시 뽑았다(8회).
- **종족의 이름보다 몸을 쓴다.** 가오리를 `stingray monster ... bat-like wing fins`로 다시 뽑으니 용이 되었다. 처음 그림의 몸을 두고 얼굴만 고치는 편이 맞았다.
- **관을 쓴 투구는 실크해트가 된다**(1708). `no hat`과 닫힌 투구로 바꿨다.
- **머리 뒤의 원반은 말로 되지 않는다.** `behind the head`가 머리 위의 접시가 되었다. 검은 태양의 해는 받은 그림(1722)에서 접시를 지우고 손으로 찍은 것이다. 동작을 뽑을 때는 그대로 따라왔고, 이동의 몇 장에서는 해 안에 불꽃이 인다.
- **먼지를 막으려면 먼지를 말하지 않는다.** `no dust`를 넣은 포식자와 곰의 공격에 먼지가 꼈다. `clean empty background`와 `the body and all four legs stay perfectly still`이 맞았다.
- **멀리 뻗는 무기는 뻗은 모습을 쓴다.** 사슬병의 첫 공격(1802)은 철퇴가 앞으로 나가지 않았다. `the chain is stretched out straight and level to the right past the shield`를 넣은 1862가 맞았다.
- 속박관의 손과 사슬병의 팔은 진홍색으로 나와 빨강 팀으로 보였다. 스크립트가 회색 살로 바꾼다(`gray_skin`).
- 봉인공의 짐은 등에 진 상자 안에 보인다(`BASKETS`).
- 투사체 5종(화살, 고리, 재, 검은 공, 칼)은 `art/demon_shots/`에 스크립트가 찍는다.

### 14.3 남은 것

- 강림하는 효과는 17장에서 만들었다.
- 죽는 동작은 19장에 있다.

---

## 15. 마족 건물

검은 현무암과 검은 쇠에 상아색 뿔, 주황 불빛입니다. 지붕과 깃발이 팀 색입니다. 야성의 회관만 수인의 집이라 통나무로 짓습니다.
PixelLab **10회**이고 다시 뽑은 것은 없습니다. 만드는 방법은 7.1과 같습니다. `anchorY`의 바닥은 3×3과 심연 왕좌가 36, 2×2가 24, 심연의 성전이 28입니다.

| 건물 | 받은 캔버스 | 그림 크기 | 시드 | 팀 색 |
|---|---|---|---|---|
| 심연 왕좌 `demon_throne` | 88×64 | 84×62 | 1911 | 13% |
| 서약 비석 `demon_oath_stele` | 48×48 | 42×44 | 1912 | 39% |
| 심연 채굴단 `demon_abyss_mine` | 48×48 | 42×38 | 1913 | 30% |
| 계약 서고 `demon_pact_archive` | 64×64 | 62×53 | 1914 | 25% |
| 균열문 `demon_rift_gate` | 48×48 | 46×42 | 1915 | 17% |
| 야성의 회관 `demon_wild_hall` | 64×64 | 56×47 | 1916 | 19% |
| 가시 법정 `demon_thorn_court` | 64×64 | 62×53 | 1917 | 12% |
| 파멸 제단 `demon_ruin_altar` | 64×64 | 62×57 | 1918 | 18% |
| 지옥의 용광로 `demon_hell_furnace` | 48×48 | 46×46 | 1919 | 10% |
| 심연의 성전 `demon_cathedral` | 44×60 | 34×56 | 1920 | 22% |

### 15.1 문장

처음과 끝은 9.1과 같습니다.

| 건물 | 문장의 핵심 |
|---|---|
| 심연 왕좌 | demon abyss throne fortress, very wide and massive. A huge black iron and dark basalt castle with glowing orange cracks, in the middle a giant black throne chair with a tall back carved like a horned demon head with two giant curved ivory horns, a wide bright blue slate roof on each of two thick side towers, a pointed gate glowing orange inside, two long banners |
| 서약 비석 | demon oath stele, small and low shrine. A thick black stone tablet with rounded top and rows of glowing orange runes stands under a wide bright blue slate gable roof carried by two short black iron pillars, two small ivory horns on the roof ends, black iron chains |
| 심연 채굴단 | demon mine over a rift, small and low. A black iron mining frame with a big iron claw on a chain that pulls a big cluster of tall glowing violet crystals out of a round black stone pit, a wide bright blue canvas roof, two ivory horns on the frame corners |
| 계약 서고 | demon pact archive library. A wide hall of dark gray basalt with a wide bright blue slate roof, a giant unrolled parchment scroll with red wax seal over a black double door, tall bookshelves full of colorful books in open arches left and right |
| 균열문 | demon rift gate portal, small. A thick round arch of black basalt with glowing orange runes, inside a swirling glowing orange and yellow portal, two giant curved ivory horns, a wide bright blue cloth canopy and a banner on each side, two stone steps |
| 야성의 회관 | beastkin wild lodge. A big wooden log longhouse with a wide steep bright blue shingle roof, a giant carved wooden wolf head over the round open doorway, a bear totem post on the left and a hawk totem post on the right, brown furs, two small torches |
| 가시 법정 | demon thorn courthouse. A grand court of dark gray stone with four thick black pillars, a wide bright blue slate pediment roof with a golden pair of scales, huge black thorn vines with long ivory thorns, a tall black double door, wide stone stairs |
| 파멸 제단 | demon ruin altar temple. A wide stepped black basalt temple with glowing orange lava cracks, on top a big black sun disc with a burning orange rim held by two giant curved ivory horns, two wide side wings with bright blue slate roofs, orange fire bowls, long banners |
| 지옥의 용광로 | hell furnace, small and low. A squat round black iron furnace shaped like a horned demon face, orange lava glows in its wide open mouth and in the eyes, two thick curved ivory horns, a wide bright blue slate roof with a short chimney, black pipes, a small anvil |
| 심연의 성전 | demon abyss cathedral, one whole tall slim building. A tall narrow gothic cathedral tower of black stone with gold trim, a very tall pointed bright blue slate spire roof with two ivory horns at its foot, a big round window with glowing orange light, a tall pointed black door, a long banner on each side |

### 15.2 알게 된 것

- **건물의 `wing`은 날개가 되기도 한다.** 파멸 제단의 `two wide side wings with bright blue slate roofs`는 깃털 날개가 되었다. 멀리서도 제단임을 알 수 있어 그대로 쓴다.
- 채굴단과 회관, 제단에만 풀이 깔려 왔다. 걷어 내는 줄은 `BUILDINGS`에 있다. 회관의 곰 기둥에 있던 초록 목도리도 풀로 보여 나무색이 되었다.
- 채굴단의 결정은 다른 종족의 정제소처럼 게임의 마정석 색으로 바꾼다.

### 15.3 남은 것

- 짓는 중과 무너진 그림은 18장에 있다.

---

## 16. UI

경기 화면의 틀과 단추, 명령 아이콘, 커서입니다. 여섯 종족이 함께 쓰므로 어느 종족의 것도 아닌 어두운 석판에 청동 테입니다.
PixelLab **35회**입니다(쓴 그림 28, 버린 그림 7). `art/ui/*_raw.png`가 받은 그림이고 `py scripts/ui_sheets.py`가 게임용 그림을 만듭니다.

| 묶음 | 파일 | 화면에서의 크기 |
|---|---|---|
| 패널 | `panel` | 모서리 20px(10도트), 가운데가 되풀이된다. 미니맵, 선택, 명령이 함께 쓴다 |
| 단추 | `button`, `button_held` | 모서리 8px(4도트). 스크립트가 찍는다. 잠긴 것과 가리킨 것은 게임이 밝기로 나눈다 |
| 커서 | `cursor_default`, `_move`, `_drag`, `_attack` | 도트 2배. 앞의 셋은 화살표 한 장에서 스크립트가 만든다 |
| 아이콘 25 | `move`, `stop`, `hold`, … | 24도트를 그대로. 1080p의 명령 단추에서 1도트가 1px다 |
| 문장 | `emblem` | 아무것도 고르지 않았을 때의 초상화. 도트 2배 |
| 게임의 제목 | `title` | 188×48, 1080p에서 도트 3배. PixelLab이 아니라 `py scripts/title_logo.py`가 획을 찍는다. 글꼴을 쓰지 않아 글꼴의 라이선스와 관계없다 |
| 게임의 아이콘 | `game.ico` | 창과 `RTS.exe`. 48, 96, 256은 문장, 16~40은 병력의 투구. 크기마다 도트의 정수배. `py scripts/game_icon.py`가 `emblem.png`와 `army.png`로 만든다 |
| 첫 화면의 풍경 | `lobby` | 640×360을 비율 그대로 화면에 꽉 채운다. 1080p에서 도트 3배. PixelLab 4회(쓴 것 1) |
| 풍경의 움직임 | `lobby_fire`, `lobby_flags`, `lobby_tree`, `lobby_river` | 풍경과 다른 도트만 담은 프레임 줄. PixelLab 9회(PixMiniMax 16장, 쓴 것 불과 깃발 4회). `py scripts/lobby_motion.py`가 불과 깃발은 받은 그림에서 정한 자리만 오리고, 나무의 빛, 반딧불, 강물은 직접 그린다. `lobby.png`를 바꾸면 자리도 다시 정해야 한다 |

### 16.1 문장

Pixen, `single color outline`, 배경 제거. 아이콘은 24×24에 `low detail`이고 문장은 모두 `game icon: … bold simple shape, centered`입니다.

| 그림 | 시드 | 문장의 핵심 |
|---|---|---|
| `panel` (64×64) | 2001 | square game user interface panel, flat front view, empty plain dark slate blue-gray stone surface, thin bronze metal border with small ornate bronze corner brackets and rivets, symmetrical |
| `lobby` (640×360) | 3004 | 배경 있음, `lineless`, `highly detailed`, `side`: fantasy world panorama at twilight, giant glowing green world tree on the far left side, tall human castle with blue roofs next to it, dwarven mountain forge with orange furnace light on the right, dark gothic undead spire at the far right, wide misty dark valley with a river in the middle, large calm empty dark teal sky, no people, no text |
| `emblem` (52×52) | 2035 | one closed steel knight helmet with golden trim and a big ivory feather plume, in front of two crossed swords |
| `cursor` (20×20) | 2036 | one ivory and gold arrow pointer pointing to the upper left, thick black outline |
| `attack_move` | 2010 | two crossed steel swords with golden hilts |
| `armor` | 2011 | one round steel shield with golden rim and boss |
| `move` | 2012 | one brown leather boot with golden buckle, side view |
| `supply` | 2014 | one roasted meat leg on a bone |
| `stop` | 2015 | one raised open hand in a steel gauntlet, palm to the viewer |
| `hold` | 2016 | one tall wooden tower shield with steel rim and a golden cross |
| `build` | 2017 | one builder hammer with big steel head and wooden handle, diagonal |
| `repair` | 2018 | one big steel open-end wrench, diagonal |
| `attack` | 2019 | one straight steel sword with golden hilt, diagonal, point up right |
| `patrol` | 2020 | two thick golden curved arrows chasing each other in a circle |
| `cancel` | 2021 | one thick bright red X cross mark |
| `auto_repair` | 2022 | one big bronze gear wheel with a hole in the middle |
| `research` | 2024 | one open old book with parchment pages and brown leather cover |
| `descend` | 2025 | a round glowing orange portal ring with a thick ivory arrow pointing down |
| `hold_pacts` | 2026 | one parchment contract scroll with a big red wax seal |
| `army` | 2027 | one closed steel knight helmet with golden trim and a short plume |
| `dirge_of_death` | 2028 | one bronze church bell with a small skull on it, pale green sound waves on both sides |
| `blood_pact` | 2030 | one golden goblet full of dark red liquid |
| `binding_chain` | 2031 | three thick black iron chain links in a diagonal row with an orange glow |
| `rift_collapse` | 2033 | a jagged black and violet crack in space with a bright white core |
| `unknown` | 2034 | one golden question mark, thick |
| `split` | 2041 | two separate round glowing pale green magic balls with a golden lightning bolt between them |
| `blood_drain` | 2042 | one fat red teardrop with pointed top and wide round bottom, white shine |
| `abyssal_brand` | 2043 | one burning orange demon skull with two long curved ivory horns |
| `gather` | 2045 | one iron mining pickaxe with a long thin curved double pointed head, dark wooden handle, next to one small gold nugget |

### 16.2 알게 된 것

- **24×24로 바로 뽑아도 아이콘은 또렷하다.** 크게 뽑아 줄이는 것보다 낫다. 물건 하나만 말한다.
- **곡괭이와 망치는 작으면 같아 보인다.** 채집에 금덩이를 넣고 손잡이가 기우는 쪽을 반대로 했다.
- **나누어지는 모습은 말로 되지 않는다.** `orb splitting into two`는 구슬 하나였다. 끝난 모습(두 구슬)을 말한다.
- 받은 패널의 가운데는 금이 가 있고 글자를 읽기에 밝다. 스크립트가 테의 왼쪽 위 모서리만 쓰고 가운데는 어두운 색으로 채운다.

### 16.3 남은 것

- 효과는 17장에서 만들었다.
- 옛 유닛(`warrior`, `archer`, `worker` 등)과 옛 건물의 그림, 초상화, 훈련·건설 단추는 빌린 그림이다. 여섯 종족의 경기에는 나오지 않는다. `DataRegistry.cpp`의 기본값도 그 그림을 가리킨다.
- 연구의 아이콘(`command.research.*`)은 연구 브랜치가 들어온 뒤에 바꾼다. 근접 공격은 `attack`, 방어는 `armor`, 기술은 16.1의 것을 쓸 수 있다.

---

## 17. 효과

2026-12-30. `art/effects/`, `scripts/effect_sheets.py`. 유해의 뼈(Pixen 1회) 말고는 모두 PixelLab의 **효과 도구(`vfx_workbench`)**로 만들었고 이 도구는 횟수를 쓰지 않는다.

### 17.1 방법

1. 효과 도구에 레이어(불티, 고리, 연기, 별, 불꽃)와 색 단계를 적은 조리법을 주고, 나온 프레임을 본 뒤 고친다. 같은 시드는 같은 그림이다.
2. 받은 프레임 판을 `art/effects/<이름>_raw.png`로 둔다. 조리법은 PixelLab의 "My effects"에 `rts ...` 이름으로 있다.
3. `py scripts/effect_sheets.py`가 끝의 빈 프레임을 버리고 한 줄로 놓는다. 마법은 세 가지 색으로 만든다.
4. `animations.json`에 `effect.*`로 넣는다. **점 하나를 2배로** 보여 주므로 `displayW/H`는 원본의 두 배다.

어느 효과가 어느 그림을 쓰는지는 `WorldEffects.cpp`의 `effectKey`에 있다. 반지름이 60 이상이면 `.big`을 쓴다. 그림의 크기는 고정이고 효과의 길이에 맞춰 한 번 돈다.

### 17.2 조리법

| 그림 | 프레임 | 무엇 | 시드 | 색 단계 |
|---|---|---|---|---|
| `dust` | 56×56 | 연기 덩이 9개, 반지름 19 | 11 | `#5b4632 #8a6d4b #b89a6e #dcc59a #f2e6c8` |
| `dust_big` | 101×79 | 연기 덩이 16개, 반지름 38, 납작하게 0.5 | 12 | 위와 같다 |
| `hit` | 48×48 | 여덟 갈래 별과 불티 | 9 | `#7a2f14 #e0782a #ffd05a #fff6d6` |
| `hit_big` | 88×88 | `hit`의 1.9배와 고리 | 9 | 위와 같다 |
| `flash` | 48×48 | `hit`의 0.7배 | 9 | `#3b2f7a #7d6be0 #b9b4ff #f6f4ff` |
| `blast_big`, `blast` | 96×96 | 기본 조리법 `explosion`에서 고리를 뺀 것. 작은 것은 0.7배 | 34 (작은 것) | 기본 |
| `heal` | 56×72 | 초록 고리, 더하기 표, 빛 알갱이 | 5 | `#1f6b3a #3fae52 #8be36a #e6ffb0` |
| `magic` | 64×80 | 모이는 고리와 알갱이, 별, 퍼지는 고리 | 15 | `#1f4f7a #2f9ac0 #6fe0e8 #e8ffff` (보라와 금색은 스크립트) |
| `descend` | 72×104 | 불기둥, 빛줄기, 바닥 고리, 불티 | 7 | `#3a0f16 #8c1f1a #d9481c #ff9a2e #ffe9a0` |
| `gather` | 36×36 | 돌조각과 반짝임 | 8 | |
| `fire_1`~`fire_3` | 32×44 | 되풀이되는 불꽃. 혀 3, 5, 2개 | 3, 19, 42 | |
| `remains` | 28×28 | Pixen: small pile of old bones lying flat on the ground with one ivory skull on top and a few ribs, compact low heap, game prop, centered | 2101 | |

### 17.3 남은 것

- 투사체의 노란 점과 옛 궁수의 화살, 바닥의 그을음과 고리는 코드가 그린다. 옛 유닛은 1장의 10에서 다룬다.
- 움직이는 물은 없다. 죽는 동작은 19장에 있다.

---

## 18. 짓는 중과 무너진 건물

건물 59채마다 따로 그리지 않고, 종족 6개와 크기 3개(2×2, 3×3, 4×4)마다 공사장 하나와 폐허 하나를 함께 쓴다. 모두 36장이고 PixelLab **47회**를 썼다.
이름은 `<종족>_site_<칸>`과 `<종족>_ruin_<칸>`이고 그 종족의 `art/<종족>_buildings/`에 있다.

- **짓는 동안**: 앞 절반은 공사장만 보인다. 뒤 절반은 공사장 앞에서 완성된 건물이 바닥부터 한 줄씩 올라온다.
- **무너지면**: 폐허가 30초 남고, 마지막 3초 동안 땅으로 가라앉는다. 그 자리에 다시 지으면 바로 사라진다. 짓다가 무너진 자리에는 남지 않는다.
- 폐허는 그림일 뿐이다. 길을 막지 않고 규칙과 해시에도 들어가지 않는다.

### 18.1 그림 크기와 시드

공사장 `site`

| 종족 | 2×2 | 3×3 | 4×4 |
|---|---|---|---|
| 인간 | 36×29 (9112) | 58×40 (9183) | 78×48 (9104) |
| 드워프 | 40×29 (9122) | 54×38 (9123) | 66×46 (9124) |
| 요정족 | 32×24 (9132) | 62×35 (9175) | 84×42 (9174) |
| 몬스터 | 38×30 (9142) | 54×43 (9176) | 80×53 (9144) |
| 언데드 | 38×32 (9152) | 58×41 (9153) | 76×50 (9154) |
| 마족 | 38×28 (9162) | 56×38 (9163) | 80×53 (9164) |

폐허 `ruin`

| 종족 | 2×2 | 3×3 | 4×4 |
|---|---|---|---|
| 인간 | 42×28 (9272) | 56×25 (9273) | 82×38 (9204) |
| 드워프 | 42×25 (9274) | 58×27 (9223) | 80×40 (9224) |
| 요정족 | 46×28 (9232) | 52×25 (9233) | 82×39 (9234) |
| 몬스터 | 46×28 (9242) | 60×30 (9275) | 84×35 (9244) |
| 언데드 | 46×19 (9252) | 60×33 (9253) | 82×42 (9254) |
| 마족 | 48×32 (9262) | 58×30 (9263) | 80×37 (9264) |

캔버스는 공사장이 48×40, 64×52, 88×64이고 폐허가 48×32, 64×36, 88×44다. 요정족 공사장(64×44, 88×56)과 몬스터 3×3(64×48)은 다르다. 나머지 설정은 7.1과 같다.
`scripts/building_sheets.py`의 `STAGES`가 받침을 자를 줄을 갖고 있고, `anchorY`는 건물과 같이 `높이 − 바닥`(2×2가 24, 나머지가 36)이다.

### 18.2 문장

- **공사장**: `… under construction, straight front elevation, flat facade facing the viewer, level horizontal base. A low unfinished wall of <돌> with uneven top, <비계>, one small bright blue flag on a pole. No roof. Not isometric. No ground, no grass, no shadow, no people.`
- **폐허**: `low pile of rubble, wide and flat, front view. Tumbled <돌>, <부러진 기둥>, <파란 조각>. No door, no wall, no building, only a heap. No fire, no smoke. No ground, no grass, no shadow, no people.`

| 종족 | 돌과 뼈대 | 팀 색 |
|---|---|---|
| 인간 | light warm gray stone, oak scaffolding, a wooden crane | 깃발, 지붕널 |
| 드워프 | dark gray granite, iron girders with brass rivets, a brass gear | 깃발, 철판 |
| 요정족 | thick curling pale brown roots, smooth white stones, golden lanterns | 꽃봉오리, 꽃잎 |
| 몬스터 | rough brown rocks, crooked logs tied with rope, ivory rib bones | 넝마 깃발, 천 |
| 언데드 | dark slate gray stone, crooked dark wood, ivory bones and skulls | 찢긴 깃발, 기와 |
| 마족 | black basalt with glowing orange lava cracks, black iron, ivory horns | 깃발, 천 |

### 18.3 알게 된 것

- **"집", "오두막"이라고 하면 집이 나온다.** `destroyed house`는 멀쩡한 문이 있는 집을, `fairy house just growing`은 다 자란 나무집을 주었다. 무엇을 짓는지 빼고 재료와 모양만 적자 나왔다.
- 두 배로 그린 그림에서 줄 단위로 잘라 올리므로 점의 크기가 바뀌지 않는다. 그래서 이 그림과 건물 그림은 정확히 두 배로 보여 주어야 한다.

---

## 19. 죽는 동작

여섯 종족의 유닛 77종이 쓰러지고, 누워 있다가, 땅으로 가라앉는다. PixelLab **79회**(전령과 뼈 짐꾼만 두 번).

모두 PixMiniMax 8장, `side · east`, 첫 그림은 기준 그림, 마지막 그림은 비움.

`hitFrame`은 땅에 닿는 장, 누운 높이는 도트 줄 수이다.

**인간**

| 유닛 | 시드 | `hitFrame` | 누운 높이 |
|---|---|---|---|
| 시민 | 1101 | 5 | 33 |
| 신병 | 1102 | 3 | 29 |
| 투창 민병 | 1103 | 4 | 22 |
| 방패병 | 1104 | 4 | 27 |
| 장창병 | 1105 | 3 | 24 |
| 중쇠뇌병 | 1106 | 4 | 24 |
| 투석기 | 1107 | 4 | 14 |
| 전령 | 1128 | 4 | 26 |
| 왕국 기사 | 1109 | 3 | 26 |
| 연금술사 | 1110 | 4 | 23 |
| 의무병 | 2151 | 4 | 24 |
| 전투 마법사 | 1111 | 4 | 30 |
| 활공기 | 1112 | 4 | 23 |
| 하늘 수호병 (`art/pegasus`) | 1113 | 3 | 30 |

**드워프**

| 유닛 | 시드 | `hitFrame` | 누운 높이 |
|---|---|---|---|
| 채굴공 | 1201 | 3 | 23 |
| 측량사 | 1202 | 3 | 29 |
| 방벽병 | 1203 | 4 | 23 |
| 화승총병 | 1204 | 3 | 23 |
| 정비공 | 1205 | 3 | 33 |
| 룬 골렘 | 1206 | 4 | 21 |
| 궤도차 | 1207 | 3 | 15 |
| 불꽃 분사차 | 1208 | 4 | 18 |
| 별쫓이 포차 | 1209 | 4 | 24 |
| 천둥 이동포 | 1210 | 4 | 20 |
| 중폭격 비행선 | 1211 | 5 | 15 |
| 태엽매 | 1212 | 4 | 30 |

**요정족**

| 유닛 | 시드 | `hitFrame` | 누운 높이 |
|---|---|---|---|
| 엘프 숲지기 | 1301 | 3 | 31 |
| 엘프 장궁수 | 1302 | 4 | 21 |
| 사슴 궁기병 | 1303 | 4 | 39 |
| 등불 페어리 | 1304 | 4 | 20 |
| 꽃가루 페어리 | 1305 | 4 | 23 |
| 불씨 | 1306 | 4 | 13 |
| 물결 | 1307 | 4 | 11 |
| 산들 | 1308 | 3 | 17 |
| 흙결 | 1309 | 5 | 16 |
| 증기령 | 1310 | 3 | 31 |
| 잿바람 | 1311 | 5 | 16 |
| 용암령 | 1312 | 4 | 28 |
| 뇌운령 | 1313 | 5 | 12 |
| 갯벌령 | 1314 | 3 | 24 |
| 모래폭풍 | 1315 | 5 | 16 |

**몬스터**

| 유닛 | 시드 | `hitFrame` | 누운 높이 |
|---|---|---|---|
| 굴고블린 | 1401 | 4 | 26 |
| 고블린 그물꾼 | 1402 | 4 | 25 |
| 갈퀴늑대 | 1403 | 2 | 24 |
| 철갑멧돼지 | 1404 | 2 | 37 |
| 리자드족 독창수 | 1405 | 4 | 31 |
| 늪거미 | 1406 | 3 | 48 |
| 고대 지룡 | 1407 | 2 | 38 |
| 바위트롤 | 1408 | 3 | 35 |
| 문파괴자 오우거 | 1409 | 4 | 30 |
| 칼깃 하피 | 1410 | 4 | 30 |
| 비늘 와이번 | 1411 | 3 | 33 |
| 오크 몰이꾼 (`art/orc_warrior`) | 1412 | 3 | 25 |

**언데드**

| 유닛 | 시드 | `hitFrame` | 누운 높이 |
|---|---|---|---|
| 묘지기 | 1501 | 3 | 32 |
| 뼈 짐꾼 | 2152 | 3 | 24 |
| 시체 수습차 | 1502 | 3 | 18 |
| 해골 방패수 | 1503 | 4 | 26 |
| 뼈투창수 | 1504 | 3 | 25 |
| 구울 | 1505 | 3 | 26 |
| 장송사 | 1506 | 3 | 18 |
| 잔해병 | 1507 | 4 | 17 |
| 봉합 거수 | 1508 | 5 | 35 |
| 납골 투척기 | 1509 | 3 | 27 |
| 뱀파이어 결투사 | 1510 | 3 | 27 |
| 정찰 박쥐 떼 | 1511 | 5 | 17 |
| 밤날개 백작 | 1512 | 3 | 29 |

**마족**

| 유닛 | 시드 | `hitFrame` | 누운 높이 |
|---|---|---|---|
| 봉인공 | 1601 | 2 | 29 |
| 사슬병 | 1602 | 3 | 28 |
| 균열궁수 | 1603 | 4 | 32 |
| 쇄도자 | 1604 | 4 | 24 |
| 속박관 | 1605 | 4 | 20 |
| 성벽포식자 | 1606 | 1 | 44 |
| 재폭풍 가오리 | 1607 | 5 | 26 |
| 검은 태양 | 1608 | 4 | 29 |
| 늑대 수인 추적자 | 1609 | 3 | 26 |
| 곰 수인 문지기 | 1610 | 5 | 39 |
| 매 수인 척후대 | 1611 | 4 | 31 |

### 19.1 문장

- **사람**: `The <누구> is defeated. He jerks back, his knees give way, he falls backward to the left and lands flat on his back on the ground, the <무기> drops flat beside him. In the last frames he lies completely still on the ground, body horizontal, <모자> on the left, feet on the right. The ground line stays the same. No blood, no effects, no dust, the camera does not move.`
- **기계**: `The wooden siege machine breaks down. … everything drops into a low heap of broken beams, wheels and the blue cloth … less than half as high as the machine was.`
- **말과 기수**: `The tired horse lies down to sleep together with its rider. The front legs fold, the horse sinks to its knees and rolls onto its side … The ground around them stays clean and empty.`
- **나는 유닛**: `The <누구> faints in the air. The wings go limp, it drops straight down to the bottom of the picture and lands lying on the ground … lies completely still and low at the bottom.`
- **정령**: 몸이 꺼지고 재, 물웅덩이, 돌무더기, 모래 더미가 되어 천만 그 위에 남는다고 적는다.
- **뼈**: `The skeleton falls apart. The bones come loose … only a low heap of bones with the skull … lies completely still on the ground.`
- **짐승**: `The tired <짐승> lies down to sleep …`

### 19.2 게임에서

- 0.8초에 쓰러지고 모두 8초 동안 있다. 마지막 1.5초에 한 줄씩 땅으로 내려간다.
- 공중 유닛은 `hitFrame`까지 56px를 점점 빨리 떨어진다. 공중 유닛과 기계는 닿을 때 먼지가 난다.
- 바라보던 쪽으로 쓰러진다. 서 있는 유닛은 누운 유닛 위로 지나가고, 언데드의 유해는 그 위에 보인다.
- 한 번에 64명까지 눕는다. 더 죽으면 가장 먼저 누운 것이 사라진다.

### 19.3 알게 된 것

- 받은 8장 가운데 몇 장은 빼거나 두 번 쓴다: 모래폭풍(기둥처럼 솟는 장), 흙결, 칼깃 하피, 해골 방패수, 뼈투창수(흙먼지), 검은 태양(고리의 부스러기). `scripts/unit_sheets.py`의 `death`에 순서가 있다.
- **말이 "쓰러진다"고 하면 `No blood`를 적어도 피가 나왔다**(1108). 지쳐 눕는다고 적고 피라는 말을 아예 빼자 깨끗했다.
- 색은 서 있을 때의 16색을 그대로 쓴다. 누운 장까지 넣어 색을 고르면 이미 있는 시트의 색이 바뀐다. 스크립트는 새 색을 가장 가까운 색으로 돌린다.
- 쓰러지는 장에서는 12도트보다 작은 조각(불티, 부스러기)을 지운다. 활공기, 투석기, 비행선은 가장 큰 덩어리만 남긴다.
- 땅보다 5줄 넘게 아래에 누운 그림은 스크립트가 올린다(천마 등). 땅 위에 떠서 누운 매 수인 척후대와 정찰 박쥐 떼는 내린다.
- 발 아래 6줄부터 잰 높이가 56줄, 발 아래가 6줄을 넘으면 가라앉을 때 잘린다(`WorldEffects.cpp`의 `kLying`, `kBelowFeet`).

### 19.4 남은 것

- 옛 종족(빌린 그림)의 유닛은 먼지만 난다.
- 철갑멧돼지, 갈퀴늑대, 고대 지룡, 성벽포식자는 옆으로 넘어지지 않고 엎드려 잠든 모습이다.

---

## 20. 땅의 종류와 부속품

PixelLab **181회**(땅과 용암 8장 120, 부속품 61)를 썼습니다. `scripts/theme_sheets.py`가 `art/themes/*_raw.png`와 `art/props/*_raw.png`에서 게임이 읽는 그림과 Tiled 팔레트를 만듭니다. 맵에서 쓰는 법은 [04](04-MAP-FORMAT.md) 9장.

### 20.1 땅

`create_texture` 64×64, 시드 없음. 문장은 `<아래의 땅> seen from above, calm and very low contrast, mostly one flat color, <아래의 무늬>`. 첫 색이 바탕색입니다.

| 땅 | 문장의 핵심 | 색 |
|---|---|---|
| 바위산 `rock` | bare mountain rock ground, small scattered pebbles and a few short thin cracks | `A09686 958B7B ACA292 857B6D` |
| 요정 숲 `glade` | soft magic forest moss ground, small scattered clover tufts and very few tiny pale pink petals far apart | `74B07E 68A473 84BF8C E3C6E0` |
| 늪 `swamp` | muddy swamp ground, small scattered moss tufts and a few small mud ripples | `8A8150 7D7547 979060 6E7A3E` |
| 묘지 `grave` | ashen graveyard soil, small scattered dry grass blades and a few tiny pebbles | `8E8A98 827E8D 9B97A4 726E7D` |
| 화산 `ember` | scorched volcanic ground, small scattered basalt pebbles and a few short thin cracks | `6B5550 5F4A46 786059 4F3D3B` |
| 설원 `snow` | smooth snow field, a few small soft snow drifts and tiny dimples far apart | `DDE6EC CFDAE3 EAF1F5 BFCDD9` |
| 사막 `sand` | desert sand, a few short thin wind ripples and tiny pebbles far apart | `DDBE82 D2B176 E7CB93 C2A067` |
| 용암 `ember_liquid` | slow flowing lava, a few small dark crust plates and thin bright yellow glowing lines far apart | `E0642A C94A22 F29A3C 8E2F1E` |

- 용암이 아닌 액체는 초원의 물(`water_raw.png`)을, 물가는 초원의 물가를 색만 바꿔 씁니다. 색은 `theme_sheets.py`의 `COLORS`에 있습니다.
- 두 땅이 만나는 가장자리(`*_edges.png`)는 코드가 땅 그림을 들쭉날쭉하게 오려 만듭니다. 가장자리의 너비는 1~4도트입니다.

### 20.2 부속품

Pixen, 투명 배경, `outline: single color outline`, `view: side`. `lava_crack`만 `lineless`에 `high top-down`입니다. 문장은 `one <이름과 생김새>, chunky pixel art game prop, isolated, no soil, no base`. 크기와 시드:

- **초원:** oak 56×64 2101, pine 44×64 2102, bush 32×32 2103, flowers 28×28 2104, boulder 40×36 2119, haystack 40×40 2106, fence 48×32 2107, signpost 36×40 2108
- **바위산:** spire 48×64 2311, rubble 32×32 2112, mine_gate 56×52 2113, mine_cart 44×36 2114, stone_lantern 32×52 2115, cairn 32×36 2216
- **요정 숲:** giant_mushroom 56×64 2121, glow_mushrooms 32×32 2122, bell_flower 40×56 2123, spiral_stone 36×52 2124, ferns 32×32 2125, blossom_tree 60×64 2126
- **늪:** swamp_tree 60×64 2131, reeds 32×40 2132, totem 32×56 2133, horned_skull 52×40 2234, mossy_log 56×32 2135
- **묘지:** dead_tree 56×64 2141, tombstone 32×36 2242, mourner 36×56 2143, iron_fence 48×36 2144, bones 32×32 2245, crypt 56×60 2146
- **화산:** obsidian 48×56 2151, burnt_tree 52×64 2152, brazier 32×44 2253, chained_stone 36×60 2254, lava_crack 48×40 2355, ember_rock 44×40 2256
- **설원:** snowy_pine 48×64 2161, ice_block 44×40 2262, snowy_stump 32×32 2163, snowman 36×44 2164
- **사막:** cactus 36×52 2171, palm 60×64 2172, mesa 52×44 2373, cattle_skull 32×32 2174, dry_grass 32×32 2375

### 20.3 알게 된 것

- 문장에 `cute`를 넣으면 화로, 얼음, 용암 바위에 **눈과 입**이 생긴다. 빼고 `rugged`, `natural stone`이라고 하면 사라진다.
- `no grass`를 넣어도 잔디나 흙의 받침이 자주 붙는다. `flat stone foot`, `rubble at the foot`처럼 무엇이 있는지를 말하는 편이 낫다. 남은 것은 `theme_sheets.py`의 `FEET`가 아래 몇 줄을 자른다.
- 정육면체로 나오는 돌은 `irregular`, `mesa with vertical cliffs`처럼 생김새를 말한다.
- 부속품은 팀의 색을 쓰지 않는다. `palette_map`은 파랑을 팀의 색으로 바꾸므로 얼음과 빛버섯에는 쓰지 않았다.

### 20.4 남은 것

- 액체는 움직이지 않는다. 화로의 불도 멈춰 있다.

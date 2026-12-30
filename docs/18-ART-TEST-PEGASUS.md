# 18. 그림 시험: 천마 기사 (도트)

> **상태: 기준 그림, 날갯짓, 창 던지기를 만들어 게임에 넣었다(2026-12-27).** 팀 색은 기준에 못 미친다.

작성: 2026-12-27

**알아낼 것은 하나입니다: 사람이 탄 비행 짐승도 오크 전사와 같은 방법으로 만들 수 있는가.** 답은 **된다**입니다. 기준 그림과 두 동작에 8회 들었습니다(오크 전사는 23회).
방법, 합격 기준, 공통 규칙은 [16장](16-ART-TEST-ORC-WARRIOR.md)과 [15장](15-RACE-DESIGN.md) 7장을 따르고, 여기에는 다른 것만 적습니다.

---

## 1. 규격표

| 항목 | 값 | 오크 전사 |
|---|---|---|
| 캔버스 | **128×128 도트**, 배경 투명 | 96×96 |
| 그림의 크기 | 가로 76, 세로 66도트 (투구 술부터 말굽까지) | 49 × 46 |
| 자리 | **네 말굽의 가운데**가 가로 64, 가장 낮은 말굽의 바닥이 세로 104 | 두 발의 가운데 48, 발바닥 88 |
| 남는 여백 | 위 38, 아래 24, 왼쪽 20, 오른쪽 32 | |
| 화면 크기 | 256×256, 정확히 2배. 그림은 152 × 132px로 보인다 | 192×192 |
| 색 | 16색 (`scripts/sprite_palettes/pegasus.hex`) | 15색 |

- **96×96에도 서 있는 그림은 들어갑니다.** 하지만 좌우로 10도트씩만 남아, 창을 내지르면 가장자리에 닿습니다. 그래서 128로 정했습니다.
- 128×128 동작은 8프레임에 1회로, 96×96과 값이 같습니다. 12~16프레임은 2회입니다(96×96은 12프레임까지 1회).
- 아래 여백 24는 날개를 내려칠 자리입니다.
- 게임에 넣을 때의 값은 `sourceW/H` 128, `displayW/H` 256, `anchorX` 128, `anchorY` 208, `trim` false, `shadowW` 84입니다. 높이 56px는 게임이 더합니다([ADR-0017](adr/0017-flying-units.md)).

| 부분 | 색 |
|---|---|
| 외곽선 | `#2B1D16` |
| 말과 날개 | `#A87A53` `#CFA679` `#E9D6AE` `#FBF3DC` |
| 갈기, 꼬리, 말굽, 창대 | `#7A3414` `#C2631F` `#F0A04A` |
| 강철 | `#5E6E7A` `#9AA9B0` `#E8EFF2` |
| 얼굴 | `#D9775A` `#F5BE94` |
| **팀 색**: 말의 천, 가슴 띠, 투구 술, 윗옷 | `#2A5685` `#3F7FBF` `#7FB2E0` |

---

## 2. 만든 과정

기준 그림은 모두 Pixen으로 5회 썼습니다.

| 시도 | 결과 |
|---|---|
| 처음 문장, 80×72, 시드 61 | 탈락. 날개가 말이 아니라 기사의 등에서 난 것처럼 보이고 창이 위를 향한다 |
| 처음 문장, 시드 62 | 탈락. 창대가 말의 머리에 가려 창날만 떠 있다 |
| 고친 문장, 시드 63 | **골랐다.** 날개가 말의 몸에서 나오고 창이 앞 아래를 향한다. 다만 이마에 뿔이 있고 주둥이가 분홍이다 |
| 뿔과 주둥이 고치기, 시드 71 | **썼다.** 나머지는 그대로 남았다 |
| 가슴 천을 넓히고 투구 술 달기, 시드 81 | 술만 옮겨 왔다. 넓힌 천은 몸통을 상자처럼 덮어 나는 느낌이 사라진다 |

**1) 만들기** (Pixen, 80×72, side · east, Single color outline, Medium detail, Remove background)

```text
super-deformed chibi pegasus with a small knight rider, in flight, full body, side view facing right. The pegasus: warm ivory white coat, big head, short thick body, chestnut brown mane and tail, all four short legs tucked up in a gallop. One huge ivory feathered wing grows out of the horse's shoulder in front of the rider's leg and spreads up and back across the picture, as large as the horse's body; the far wing shows behind it. The knight: huge head in a square open-faced gray steel helmet with the face visible, short body, bright blue tunic, one short spear pointing forward and down past the horse's head. A wide bright blue cloth drapes over the horse's back and flank and hangs down past its belly. No ground, no shadow.
```

**2) 고치기** (Edit image, Pixen)

```text
Remove the horn from the horse's forehead: only the brown forelock hair is there. Change the pink muzzle into a longer light brown horse muzzle with a dark nostril. Make the horse's eye dark brown. Keep everything else exactly the same: the knight, helmet, spear, wings, blue cloth, legs, tail and pose. No ground shadow.
```

**3) 투구 술** (Edit image, Pixen. 술의 도트 48개만 2번 그림으로 옮겼다. 투구의 자리가 똑같다)

```text
Turn the thin blue chest strap of the horse into a wide bright blue cloth that covers the horse's whole chest and shoulder down to the top of the front legs, the same blue as the cloth on its back. Add a short bright blue feather plume on top of the knight's helmet. Keep everything else exactly the same: the helmet, face, spear, wings, horse head, legs, tail and pose. No ground shadow.
```

- **날개가 어디서 나오는지 적어야 합니다.** `wings swept back behind the rider`라고 쓰면 기사의 날개가 됩니다.
- `pegasus`라는 말이 뿔을 불러올 수 있습니다. 고치기 1회로 없앴습니다.
- 색은 가장 가까운 팔레트 색으로 바꾸되, 다섯 색은 손으로 정했습니다. `pegasus.hex`에서 팔레트 색 뒤에 적은 색이 그것입니다. 그대로 두면 천의 중간 파랑이 밝은 파랑과 합쳐져 주름이 사라집니다.

  | 받은 색 | 바꾼 색 | 자리 |
  |---|---|---|
  | `#00A1F4` | `#3F7FBF` | 천의 중간색 |
  | `#E0C18A` | `#E9D6AE` | 말 얼굴의 그늘 |
  | `#FA8E68` | `#D9775A` | 기사 얼굴의 그늘 |
  | `#E78128` | `#F0A04A` | 갈기의 밝은 곳 |
  | `#C4D5D9` | `#E8EFF2` | 강철의 반짝임 |

그림은 `art/pegasus/`에 있습니다. `pegasus_still_raw.png`가 받은 색 그대로이고, `pegasus_still.png`가 16색입니다.

---

## 3. 잰 결과

| 확인할 것 | 결과 |
|---|---|
| 오른쪽을 본다. 네 다리와 창이 보인다 | 통과 (눈) |
| 검게 칠해도 날개 달린 말과 기수로 보인다 | 통과 (눈) |
| 반투명한 도트, 가장자리에 닿은 도트 | 없음 |
| 색 | 16색뿐이다. 팔레트와 많이 다른 도트 0% |
| **팀 색** (외곽선을 빼면) | **14.5%** (18.7%). 기준 20%에 못 미친다 |
| 말과 날개, 강철에 팀 색이 섞였는지 | 안 섞였다. 빨강으로 바꾸면 천, 띠, 술, 윗옷만 바뀐다 |

팀 색은 오크 전사의 기준 그림(16.8%)보다도 적습니다. 천이 한 덩어리로 커서 화면에서는 잘 보이지만, 빨강 팀은 게임에서 아직 보지 않았습니다.

**게임의 복사본에 임시로 넣어 봤습니다**(프로젝트의 데이터는 바꾸지 않았습니다).

| 본 것 | 결과 |
|---|---|
| 알아보기 | 떠 있는 창병과 달리 바로 천마로 보인다. 땅의 전사들 위에 겹쳐도 구별된다 |
| 크기 | 기사보다 조금 크고 다른 유닛과 어울린다 |
| 도트, 좌우 뒤집기, 그림자, 초상화 | 바르다 |
| **여럿이 모였을 때** | 폭이 152px인데 62px 간격으로 뜨므로, 나란히 서면 앞의 천마가 뒤 천마의 말 머리를 가린다. 수는 날개와 투구 술로 셀 수 있다 |

---

## 4. 날갯짓

대기와 이동에 함께 쓰는 동작 하나입니다. **PixMiniMax 1회로 됐고, 다시 뽑지 않았습니다.** 무료 체험은 11회가 남았습니다.

| 항목 | 값 |
|---|---|
| 첫 프레임 · 마지막 프레임 | 둘 다 `pegasus_still_raw.png` (128×128) |
| Frame Count · 시드 | 8 · 91. 9장이 나오고, 첫 장과 같은 마지막 장은 뺐다 |
| View · Direction · Remove background | side · east · 켬 |
| 게임에서의 속도 | 대기 8 fps(한 번에 1초), 이동 12 fps(0.67초) |

```text
flies in place facing right: both feathered wings sweep down in one strong beat until the tips point below the belly, then fold and rise back up to the raised pose. The horse's body and the rider rise a little on the downstroke and sink a little on the upstroke. The legs stay tucked, the tail and the blue cloth ripple, the spear stays pointed forward.
```

설명(`subject_description`)에는 생김새를, 처음 자세(`initial_pose`)에는 `in flight, both wings raised up and back, all four legs tucked in a gallop`을 적었습니다.

**받은 뒤에 고친 것**

- 몸이 8도트(화면 16px)나 오르내려서 **4도트로 줄였습니다**(`--bob 4`). 게임도 비행 유닛을 위아래로 4px씩 흔듭니다.
- 날개와 천에 튄 회색과 살색 도트를 둘레의 색으로 바꾸고, 넷째와 다섯째 장에서 천 위에 놓인 날개의 끊긴 테두리를 그렸습니다. 모두 111도트이고 첫 장은 기준 그림과 똑같습니다.

```powershell
py scripts/sprite_sheet.py make fly art/pegasus/pegasus_fly_raw.png fly.png --still art/pegasus/pegasus_still.png --palette pegasus --bob 4
```

`art/pegasus/pegasus_fly.png`는 이 결과에서 위의 111도트를 고친 것입니다.

**잰 결과**

| 확인할 것 | 결과 |
|---|---|
| 같은 캐릭터 | 통과. 투구 도트의 97%, 말 머리의 90%가 모든 프레임에서 같다. 나머지는 색이 조금 다르다 |
| 몸의 자리 | 가로 0도트. 오르내림 4도트 |
| 투명도, 가장자리, 색 | 통과 |
| 반복 | 끊기지 않는다 (게임에서 연속으로 찍어 봄) |
| **팀 색** (외곽선을 빼면) | **13.0%** (17.2%). 기준 20%에 못 미친다. 날개가 천을 덮는 셋째 장은 5.9% |

**게임의 복사본에서 본 것**(프로젝트의 데이터는 그대로입니다)

| 본 것 | 결과 |
|---|---|
| 제자리 비행, 이동, 좌우 뒤집기, 선택 원 | 바르다 |
| 팀 구분 | 파랑과 빨강이 붙어 싸워도 천과 가슴 띠로 구별된다. 천이 가려지는 순간은 짧다 |
| **날갯짓의 박자** | 모든 천마가 똑같이 퍼덕인다. 게임이 모든 유닛을 시계 하나로 움직이기 때문이다. 땅의 유닛보다 눈에 띈다 |
| 여럿이 나란히 | 날개를 내렸을 때는 뒤 천마의 머리가 보인다. 기준 그림만 볼 때보다 낫다 |

---

## 5. 창 던지기

처음에는 창으로 내리찌르는 공격을 1회 만들었습니다. 떠 있는 채로는 창이 적에게 닿지 않아 보여서 버리고, **창을 던지게** 바꿨습니다. 규칙과 수치도 함께 바뀌었습니다([ADR-0018](adr/0018-flyers-attack-from-a-distance.md)). 던지는 동작은 1회로 됐고, 무료 체험은 9회가 남았습니다.

| 항목 | 값 |
|---|---|
| 첫 프레임 · 마지막 프레임 | 둘 다 `pegasus_still_raw.png` (128×128) |
| Frame Count · 시드 | 8 · 111 |
| View · Direction · Remove background | side · east · 켬 |
| 게임에서의 속도 | 1.2초에 한 번. 다섯째 장(`hitFrame` 4)에 창이 떠난다 |

```text
throws the spear while flying in place facing right: the knight lifts the spear up beside the helmet with the arm bent far back, leans back, then hurls it hard forward and down with the arm swinging over. The spear leaves the hand and is gone at once, the empty arm stays stretched out in front. Then the knight pulls a new spear from behind the saddle and lowers it to the starting pose. The wings beat down once together with the throw and rise again. The horse stays in place with its legs tucked.
```

처음 자세(`initial_pose`)에는 `in flight, both wings raised up and back, all four legs tucked in a gallop, the spear held low and pointing forward`를 적었습니다.

- **던진 창이 사라지고 새 창을 꺼내는 것까지 적어야 합니다.** 그러지 않으면 빈손으로 끝나 기준 그림으로 돌아올 수 없습니다.
- 168도트를 손으로 고쳤습니다. 튄 도트를 지우고, 다섯째와 여섯째 장의 어긋난 뒷다리를 기준 그림의 것으로 다시 그리고, 마지막 장에서 날개 위로 나온 창끝을 지웠습니다. 첫 장은 기준 그림과 똑같습니다.
- 날아가는 창(`pegasus_spear.png`, 48×5)은 기사의 팔레트로 손으로 찍었습니다. 두 팀이 함께 씁니다.

```powershell
py scripts/sprite_sheet.py make attack art/pegasus/pegasus_attack_raw.png attack.png --still art/pegasus/pegasus_still.png --palette pegasus
```

기수가 몸을 크게 젖혀서 그림 전체를 겹치면 맞는 자리를 못 찾습니다. 그래서 도구는 그림의 앞쪽 절반(말의 머리와 앞다리)만 겹쳐 봅니다.

**잰 결과**

| 확인할 것 | 결과 |
|---|---|
| 몸의 자리 | 가로 0도트, 오르내림 0도트 |
| 키, 투명도, 가장자리, 색 | 통과 |
| **팀 색** | **12.8%**. 기준 20%에 못 미친다 |

**게임에서 본 것**(연속으로 찍음)

| 본 것 | 결과 |
|---|---|
| 땅의 적과 비행 유닛에게 던지기, 파랑과 빨강, 좌우 | 바르다. 땅으로는 창이 비스듬히 내려간다 |
| 창이 떠나는 자리 | 손에서 떠난다. 처음에는 말의 가슴에서 나와서 `launchHeight` 62를 넣었다 |
| 던질 때의 불꽃 | 말의 배에서 불이 튀어 없앴다. 그림이 있는 투사체(화살 포함)는 이제 불꽃이 없다 |
| 날갯짓의 박자 | 유닛마다 시작이 어긋난다 |

---

## 6. 다음

- 팀 색을 늘릴지 정한다. 세 그림이 모두 12~15%다. 싸움에서는 파랑과 빨강이 구별된다.
- 전용 효과음은 없다. 다른 유닛도 그렇다. 죽는 동작은 `22-ART-ROSTER.md` 19장에 있다.

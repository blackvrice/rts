# 16. 그림 시험: 오크 도끼 전사 (도트)

> **상태: 기준 그림과 공격 완료, 이동과 대기는 아직.** [15장](15-RACE-DESIGN.md) 9장의 A단계입니다. 코드와 데이터는 바꾸지 않습니다.

작성: 2026-12-26 · 같은 날 카툰풍에서 **도트**로 바꿈

**알아낼 것은 하나입니다: 생성 AI가 같은 캐릭터를 세 동작에서 똑같이 그려 주는가.** 되면 나머지 77개 동작도 같은 방법으로 만들고,
안 되면 돈을 쓰기 전에 방법을 바꿉니다.

도구는 도트 전용인 [PixelLab](https://www.pixellab.ai/)입니다. 기준 그림과 공격은 PixelLab MCP로 직접 뽑았습니다.

---

## 1. 규격표

### 1.1 그림

| 항목 | 값 |
|---|---|
| 캔버스 | 96×96 도트, 배경 투명 |
| 키 | 46도트 (42~50이면 합격. 발끝에서 머리 꼭대기까지, 무기 제외) |
| 발 위치 | 두 발의 가운데가 가로 48, 발바닥이 세로 88. 세 동작 모두 같다 |
| 무기 여백 | 머리 위 42, 좌우 각 48. 도끼가 이 밖으로 나가면 안 된다 |
| 방향 | 오른쪽을 보는 옆모습. 몸통만 살짝 앞으로 돌린다 |
| 비율 | SD 2.5등신. 머리가 18도트쯤 |
| 외곽선 | 짙은 갈색 1도트 |
| 빛 | 왼쪽 위. 재료마다 2~3단계. 바닥 그림자 없음 |
| 화면 크기 | 192×192, **정확히 2배** (키 92px. 지금 전사와 비슷하다) |

**크기를 바꾸거나 돌리지 않습니다.** 1.5배로 늘리거나 조금만 돌려도 도트의 크기가 들쭉날쭉해집니다. 크기가 안 맞으면 다시 뽑습니다.
게임은 도트를 섞지 않고 그대로 확대하므로(`SceneRenderer.cpp`의 `SamplerFilter::Point`) 정수배이면 또렷합니다.

### 1.2 팔레트 (15색)

| 부분 | 어두움 | 중간 | 밝음 |
|---|---|---|---|
| 외곽선 | `#2B1D16` | | |
| 피부 | `#6E4530` | `#A06A48` | `#C98F63` |
| 뼈 가슴받이, 엄니 | `#B8A77F` | `#EADFC4` | |
| 털 장화 | `#4A3024` | | |
| 도끼 자루 | `#8A5A2B` | | |
| 도끼날 | `#56544F` | `#878580` | `#C4C1BA` |
| **팀 색**: 무릎까지 오는 허리천, 팔 보호대, 볼의 칠 | `#2A5685` | `#3F7FBF` | `#7FB2E0` |
| 눈, 반짝임 | | | `#FFF8E7` |

팔레트 입력란에 붙여 넣을 목록입니다.

```text
2B1D16
6E4530
A06A48
C98F63
B8A77F
EADFC4
4A3024
8A5A2B
56544F
878580
C4C1BA
2A5685
3F7FBF
7FB2E0
FFF8E7
```

팀 색은 파랑 세 색만 다른 색으로 바꿔서 만듭니다. 도트는 색이 정해져 있으므로 정확히 바꿀 수 있습니다. 그래서 **파랑 세 색은 팀 색 자리에만** 써야 합니다.

### 1.3 동작

| 동작 | 파일 이름 | 프레임 | 게임 재생 속도 | 한 바퀴 | 내용 |
|---|---|---|---|---|---|
| 대기 | `orc_warrior_idle.png` | 8 | 6 fps | 1.33초 | 숨쉬기 |
| 이동 | `orc_warrior_move.png` | 8 | 12 fps | 0.67초 | 짧고 무거운 달리기 |
| 공격 | `orc_warrior_attack.png` | 8 | 10 fps | 0.8초 | 앞 아래로 한 번 휘두르기 |

- **세 동작 모두 끊김 없이 반복되어야 합니다.** 게임은 화면 시계로 프레임을 고르고 공격이 시작되는 순간에 맞추지 않습니다.
- 공격 0.8초는 15장의 오크 전열 공격 주기입니다.

---

## 2. 만드는 순서

| 순서 | 할 일 | PixelLab 기능 | 드는 양 |
|---|---|---|---|
| 1 | ✅ 기준 그림을 뽑아 고르고 고치기 | Pixen 만들기 · 고치기 (`create_image_pixen`, `edit_image_pixen`) | 12회 썼다 |
| 2 | ✅ 고른 그림을 96×96 캔버스에 놓기 | `sprite_sheet.py place` (6장) | 없음 |
| 3 | ✅ 공격 | PixMiniMax (`animate_image_pixminimax`) | 5회 썼다 |
| 4 | 이동 | 같음 | 1~2회 |
| 5 | 대기 | 같음 | 1~2회 |

- **가장 어려운 공격을 먼저** 만듭니다. 여기서 캐릭터가 무너지면 나머지는 만들지 않습니다.
- 무료 체험은 40회이고, 공격까지 만든 뒤 23회가 남았습니다. 만들기와 고치기는 한 장에 1회, 8프레임 동작은 PixMiniMax로 1회입니다.
- 2번은 그림의 크기를 바꾸지 않고 **투명한 여백만 더하는 것**입니다. 스크립트가 두 발의 가운데를 가로 48, 발바닥을 세로 88에 맞춥니다.

**설정값.** 표에 없는 항목은 기본값 그대로 둡니다.

| 단계 | 항목 | 고를 값 |
|---|---|---|
| 기준 그림 | 캔버스 | 56×48. 그림이 캔버스를 거의 채우므로 높이가 곧 키가 된다 |
| | Camera view · Direction | side · east |
| | Outline | Single-color outline |
| | Details | Medium Detail |
| | Remove background | 켬 |
| 동작 | Reference Image | `art/orc_warrior/orc_warrior_still_raw.png` (96×96) |
| | Last frame | **첫 프레임과 같은 그림.** 끝이 처음으로 돌아와 반복이 끊기지 않는다 |
| | Frame Count | 8. 기준 그림까지 9장이 나오고, 마지막 장은 첫 장과 겹치므로 뺀다 (`--drop-last 1`) |
| | View · Direction | side · east |
| | Remove Background | 켬 |

---

## 3. 프롬프트

그대로 복사해 넣습니다.

### 3.1 기준 그림

**1) 만들기** (Pixen)

```text
super-deformed chibi orc warrior, 2.5 heads tall, huge head on a short stocky body, full body, side view facing right, standing ready. Bald, pointed ears, heavy jaw with two tusks, clay-brown skin. Broad shoulders, short legs in thick dark brown fur boots. Bone chest guard. Both hands hold one large single-edged gray iron axe across the body, blade in front on the right, below head height. Wide blue waist cloth covering the hips down to the knees, blue war paint on the cheek. No ground shadow.
```

**2) 허리천 넓히기** (Edit image, Pixen)

```text
Replace the small blue loincloth with a very wide bright blue skirt-like waist cloth that wraps all the way around the hips and hangs down to the knees, covering both thighs. Only the fur boots show below it. Keep the face, axe, arms, chest and pose exactly the same. No ground shadow.
```

**3) 팔 보호대를 파란 천으로** (Edit image, Pixen)

```text
Change both dark fur bracers on the forearms into bright blue cloth arm wraps, the same blue as the waist cloth. Keep everything else exactly the same: face, axe, handle, waist cloth, boots and pose. No ground shadow.
```

팔레트는 여기서 강제하지 않습니다. `sprite_sheet.py make`가 나중에 바꿉니다.

**결과** (2026-12-26, 12회 사용)

| 시도 | 결과 |
|---|---|
| PixFlux 56×56, 팔레트 강제, 2장 | 탈락. 둘 다 왼쪽을 보고 SD가 아니며 그림이 뭉개진다 |
| Pixen 56×56, 2장 | 또렷하지만 키가 52, 54도트로 크다. 바닥 그림자와 맨발이 나왔다 |
| Pixen 56×48, 고친 프롬프트, 4장 | 모두 오른쪽을 보고 키 44~46도트. 털 장화가 나온 시드 23을 골랐다 |
| 수정 4장 | 얼굴과 자세가 그대로 유지됐다. 허리천은 시드 31, 팔 보호대는 시드 41을 골랐다 |

- 허리천이 도끼 자루를 가려서, 수정 전 그림의 자루 도트 47개를 되살렸습니다. 두 그림의 위치가 똑같아 그대로 옮길 수 있었습니다.
- 고른 그림은 `art/orc_warrior/`에 있습니다. `orc_warrior_still_raw.png`가 PixelLab의 색 그대로이고, `orc_warrior_still.png`가 15색으로 바꾼 것입니다.
- **팀 색은 16.8%로 기준 20%에 못 미칩니다.** 이 크기에서는 1도트 외곽선이 전체 도트의 28%라서, 외곽선을 빼면 23.4%입니다. 기준을 바꿀지는 정하지 않았습니다.

고르는 기준입니다. **하나라도 어기면 다시 뽑습니다.** 이 그림이 세 동작의 첫 프레임이 되므로, 결점이 모두에 따라갑니다.

```text
[ ] 오른쪽을 본다. 정면이면 안 된다
[ ] 두 손이 도끼 자루를 쥐고 있고, 도끼날이 하나다
[ ] 두 발이 모두 보이고 바닥에 닿아 있다
[ ] 키가 42~50도트다
[ ] 피부가 갈색이고, 파랑이 허리천과 팔 보호대, 볼에만 있다
[ ] 확대하지 않고 봐도 도끼와 엄니가 보인다
```

### 3.2 동작 (Animation Action)

PixelLab은 짧게 쓰기를 권합니다. **먼저 긴 문장을 넣고, 이상하면 짧은 말로 바꿉니다.**

| 동작 | 먼저 넣을 문장 | 짧은 말 |
|---|---|---|
| 공격 ✅ | `raises the axe back over the shoulder with both hands, then chops it down hard in front, then returns to the ready stance, feet planted` | `attack with axe` |
| 이동 | `runs in place facing right with short heavy steps, holding the axe across the body` | `run` |
| 대기 | `stands still and breathes slowly, feet planted, holding the axe` | `idle` |

**공격의 결과** (2026-12-26, 5회 사용)

| 시도 | 결과 |
|---|---|
| PixMiniMax, 시드 51 | **골랐다.** 얼굴이 계속 보이고, 도끼를 어깨 뒤로 넘겼다가 내리찍는다 |
| `animate_image`, 시드 51 (2회) | 탈락. 든 팔이 다섯 프레임 동안 얼굴을 가린다 |
| PixMiniMax, 외날 도끼 설명 추가, 시드 52 · 53 | 탈락. 도끼 모양은 나아지지 않았고 든 팔이 얼굴을 가린다 |

- **같은 캐릭터가 유지됩니다.** 얼굴, 엄니, 볼의 칠, 허리천, 도끼의 모양이 8프레임 모두 같습니다. 뼈 가슴받이는 팔에 가려 두 프레임에서 거의 안 보입니다.
- 발바닥은 8프레임 모두 세로 88입니다. 가장자리에 닿은 프레임도, 반투명한 도트도 없습니다.
- 휘두르기 궤적이 적갈색으로 나와 쇠 색(`#C4C1BA`)으로 바꿨습니다. 몸과 떨어진 도트 141개뿐이라 몸은 바뀌지 않았습니다.
- 팀 색은 18.1%로 기준 20%에 못 미칩니다. 외곽선을 빼면 25.8%입니다.
- 도끼가 맞는 것은 여섯째 프레임입니다. 게임은 공격 순간에 맞춰 재생하지 않으므로 실제 피해와는 어긋납니다(1.3절).

---

## 4. 잘못 나왔을 때

| 증상 | 고치는 법 |
|---|---|
| 정면을 본다 | 가장 흔한 문제다. PixelLab도 방향 설정이 약하다고 적었다. 오른쪽을 보는 막대 인형을 대충 그려 Init image로 넣는다 |
| 피부가 초록이다 | 프롬프트의 `clay-brown skin`을 앞쪽으로 옮긴다. 팔레트는 강제하지 않는다. 그림이 뭉개진다 |
| 키가 50도트를 넘는다 | 줄이지 말고 캔버스의 높이를 낮춰 다시 뽑는다 (4의 배수) |
| 한 군데만 마음에 안 든다 | 다시 뽑지 말고 고치기(1회)로 그 부분만 바꾼다. 나머지는 거의 그대로 남는다 |
| 얼굴이 뭉개진다 | Details를 Low Detail로 낮춘다. 이 크기에서는 단순할수록 잘 읽힌다 |
| 도끼날의 모양이 프레임마다 바뀐다 | 짧은 말로 다시 만든다. 그래도 같으면 Frame Count를 4로 줄여 본다 |
| 이동하면서 앞으로 나간다 | 받은 뒤 프레임마다 옆으로 옮겨 맞출 수 있다. 다시 뽑지 않아도 된다 |
| 마지막 프레임이 처음과 안 이어진다 | 마지막 한두 프레임을 뺀다. 공격은 첫 프레임을 끝에 한 번 더 넣어도 된다 |
| 팔레트 밖의 색이 섞인다 | 받은 뒤 가장 가까운 팔레트 색으로 바꿀 수 있다. 다시 뽑지 않아도 된다 |

기준 그림이나 공격이 두 번 넘게 같은 이유로 실패하면 프롬프트를 더 고치지 말고 결과를 그대로 넘깁니다. 어디서 실패하는지가 이 시험의 답입니다.

---

## 5. 합격 기준

| | 확인할 것 | 기준 | 누가 |
|---|---|---|---|
| 1 | 세 동작의 얼굴, 엄니, 도끼, 가슴받이 | 같은 캐릭터로 보인다 | 눈 |
| 2 | 검게 칠한 그림 | 큰 도끼를 든 넓은 어깨가 보인다 | 눈 |
| 3 | 공격과 대기의 발바닥 높이 | 프레임 사이 차이 1도트 이하 | 자동 |
| 4 | 이동의 몸통 중심 | 가로로 2도트 넘게 흘러가지 않는다 (옮겨 맞춘 뒤) | 자동 |
| 5 | 투명도 | 0 아니면 255. 반투명한 도트가 없다 | 자동 |
| 6 | 캔버스 가장자리 | 그림이 닿은 프레임이 없다 | 자동 |
| 7 | 색 | 팔레트 15색뿐이다 (바꾼 뒤) | 자동 |
| 8 | 팀 색 | 불투명한 도트의 20% 이상 | 자동 |
| 9 | 첫 프레임과 마지막 프레임 | 이어 볼 때 튀지 않는다 | 눈 |

| 결과 | 다음 |
|---|---|
| 모두 통과 | 게임에서 전사 대신 움직여 본다 |
| 1만 실패 | Ludo의 도트 모델(Ignis Pixel)로 같은 기준 그림을 움직여 본다. 그것도 안 되면 기준 그림만 AI로 만들고 동작은 손으로 찍는 방식을 검토한다 |
| 그 밖의 실패 | 4장의 방법으로 한 번 더 한다 |

"자동"은 `scripts/sprite_sheet.py`가 재는 항목입니다. 키와, 팔레트로 바꾸기 전에 색이 많이 달랐는지도 함께 잽니다(5% 이하).
3번은 도끼나 휘두르기 궤적이 발 아래로 지나가면 잴 수 없을 때가 있습니다. 그때는 실패가 아니라 "직접 확인"으로 나옵니다.

---

## 6. 받은 뒤에 할 일

- **내려받기:** PNG로 받습니다. JPG나 화면 캡처는 색이 섞여 쓸 수 없습니다. 확대해서 저장하는 옵션이 있으면 1배로 받습니다.
- **한 줄로 만들기:** 게임은 가로 한 줄(768×96)만 읽습니다. 낱장, 폴더, 격자, 한 줄 시트를 모두 `scripts/sprite_sheet.py`로 바꿉니다.
  설치할 것은 없습니다. 원본은 덮어쓰지 않습니다.

  ```powershell
  py scripts/sprite_sheet.py place still.png orc_warrior_still.png
  py scripts/sprite_sheet.py make attack attack.png orc_warrior_attack.png
  py scripts/sprite_sheet.py check orc_warrior_idle.png orc_warrior_move.png orc_warrior_attack.png
  ```

  | 명령 | 하는 일 |
  |---|---|
  | `place` | 기준 그림을 96×96 캔버스에 놓고 발 위치를 맞춘다. 키를 잰다 |
  | `make` | 프레임을 한 줄로 잇고, 색을 팔레트로 바꾸고, 반투명을 없앤 뒤 잰다. `animations.json`에 넣을 값도 보여 준다 |
  | `check` | 완성된 시트를 다시 잰다. 실패가 있으면 종료 코드가 1이다 |

  - 정확히 2~8배로 확대된 그림은 1배로 되돌립니다. 그 밖의 크기 조절은 하지 않습니다.
  - 이동은 프레임마다 옆으로 옮겨 제자리에서 뛰게 맞춥니다. 머리의 가운데를 기준으로 합니다.
  - `make`의 옵션: 끝 프레임 빼기 `--drop-last 1`, 첫 프레임을 끝에 넣기 `--repeat-first`, 프레임이 96×96이 아닐 때 `--frame 64x64`.
  - 팔레트는 `scripts/sprite_palettes/`에 유닛마다 하나씩 둡니다. 다른 유닛은 `--palette`로 고릅니다.
- **게임 데이터:** 그때 `animations.json`에 넣을 값은 `sourceW/H` 96, `displayW/H` 192, `anchorX` 96, `anchorY` 176, `trim` false입니다.
- **출처 기록:** 저장소에 넣을 때 `assets/LICENSES.md`에 도구, 요금제, 만든 날짜, 프롬프트 위치를 적습니다.
  [PixelLab 약관](https://www.pixellab.ai/termsofservice)은 결과물의 소유와 상업 이용을 허용합니다. 결과물로 다른 AI를 학습시키는 것은 금지합니다.

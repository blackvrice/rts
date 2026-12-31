# 결정 기록 (Architecture Decision Records)

되돌리기 어렵거나, 나중에 "왜 이렇게 했지?"를 묻게 될 결정을 기록합니다.

## 규칙

```text
1. 기존 ADR을 수정하지 않는다. 결정이 바뀌면 새 ADR을 쓰고 기존 것을 Superseded로 표시한다.
2. 번호는 순차. 한 번 부여하면 재사용하지 않는다.
3. 짧게 쓴다. 맥락 / 결정 / 근거 / 결과 / 대안. 한 페이지를 넘기지 않는다.
4. "무엇을 포기했는가"를 반드시 적는다. 그게 나중에 가장 필요한 정보다.
```

## 상태

| 상태 | 뜻 |
|---|---|
| `Accepted` | 현재 유효 |
| `Superseded by NNNN` | 다른 결정으로 대체됨 |
| `Deprecated` | 더 이상 해당 없음 (대체 없이) |
| `Proposed` | 검토 중 |

## 목록

| # | 제목 | 상태 | 날짜 |
|---|---|---|---|
| [0001](0001-map-package-format.md) | 맵을 자체 `.rtsmap` 패키지로 배포한다 | Accepted | 2026-09-21 |
| [0002](0002-lua-triggers.md) | 트리거를 샌드박스된 Lua로 구현한다 | Accepted | 2026-09-21 |
| [0003](0003-composition-not-ecs.md) | 조합은 쓰되 전면 ECS로 가지 않는다 | Accepted | 2026-09-21 |
| [0004](0004-typeid-over-enum.md) | 타입을 enum 대신 문자열 id 핸들로 표현한다 | Accepted | 2026-09-21 |
| [0005](0005-safety-net-first.md) | 리팩터링 전에 결정론 하네스를 먼저 만든다 | Accepted | 2026-09-21 |
| [0006](0006-determinism-scope.md) | 1차 출시에서 기기 간 bit-determinism을 주장하지 않는다 | Accepted | 2026-09-21 |
| [0007](0007-editor-in-game.md) | 맵 에디터를 게임 실행 파일에 내장한다 | Accepted | 2026-09-21 |
| [0008](0008-two-phase-tick.md) | 틱을 의도 수집 / 일괄 적용 2단계로 나눈다 | Accepted | 2026-09-21 |
| [0009](0009-command-execution-tick.md) | 명령에 실행 틱을 명시하고 스케줄 큐로 적용한다 | Accepted | 2026-09-21 |
| [0010](0010-pathfinding-strategy.md) | 계층적 A* + 그룹 경로 공유. 플로우 필드 미채택 | Accepted | 2026-09-21 |
| [0011](0011-blackvrice-sdks.md) | 범용 기반 코드를 blackvrice SDK 로 교체 (Axiontela · Sonoryta) | Accepted | 2026-12-23 |
| [0012](0012-interforyta-renderer.md) | SFML 과 Dear ImGui 를 Interforyta(GraphicsUI) 로 교체 | Accepted | 2026-12-23 |
| [0013](0013-merge-diverged-lines.md) | 갈라진 두 개발 갈래를 하나로 합친다 | Accepted | 2026-12-23 |
| [0014](0014-races.md) | 참가자마다 종족을 고른다. 맵은 첫 종족의 id로 적는다 | Accepted | 2026-12-26 |
| [0015](0015-siege-and-machines.md) | 공성 무기와 기계를 넣는다. 공성은 건물과 기계만 잘 부순다 | Accepted | 2026-12-27 |
| [0016](0016-healing-and-auras.md) | 치유는 아군을 대상으로 하는 공격이고, 오라는 틱마다 다시 계산한다 | Accepted | 2026-12-27 |
| [0017](0017-flying-units.md) | 비행 유닛은 곧게 날고, 땅과는 서로 막지 않는다 | Accepted | 2026-12-27 |
| [0018](0018-flyers-attack-from-a-distance.md) | 비행 유닛은 모두 떨어져서 공격한다. 천마 기사는 창을 던진다 | Accepted | 2026-12-27 |
| [0019](0019-chasing-units-strike.md) | 시작한 공격은 끝까지 간다. 빠른 유닛은 달아나는 적을 맞힌다 | Accepted | 2026-12-27 |
| [0020](0020-no-better-starting-place.md) | 더 좋은 시작 자리는 없다. 방향은 화면이 아니라 갈 곳이 정한다 | Accepted | 2026-12-27 |
| [0021](0021-ai-attacks-the-nearest-enemy.md) | AI는 자기 본진에서 가장 가까운 적을 친다 | Accepted | 2026-12-27 |
| [0022](0022-six-factions.md) | 여섯 진영으로 간다. 자원은 금과 마정석, 기술은 MP로 쓴다 | Accepted | 2026-12-28 |
| [0023](0023-mana-mines.md) | 채취소는 지맥 위의 건물이다. 매장량은 지맥에 남고, 누가 캘 수 있는지는 매 틱 다시 구한다 | Accepted | 2026-12-28 |
| [0024](0024-recruits-become-other-soldiers.md) | 전직은 같은 유닛의 종류를 바꾸고, 맵은 종족 대신 역할을 적는다 | Accepted | 2026-12-28 |
| [0025](0025-monsters-and-afflictions.md) | 맞은 유닛이 상태를 갖고, 협공은 피해가 들어가는 길에서 판정한다 | Accepted | 2026-12-28 |
| [0026](0026-spirits-fuse-and-part.md) | 융합은 앞 번호의 유닛이 이어받고, 분리만 새 유닛을 만든다 | Accepted | 2026-12-28 |
| [0027](0027-machines-refit-and-repair.md) | 장비 교체는 전직의 장치를 쓰고, 기계의 수리는 치유와 같은 길을 가되 값을 받는다 | Accepted | 2026-12-29 |
| [0028](0028-remains-belong-to-the-ground.md) | 유해는 땅에 놓인 세계의 상태이고, 수습차는 스스로 모은다 | Accepted | 2026-12-29 |
| [0029](0029-pacts-wait-with-the-player.md) | 계약은 플레이어의 목록에서 기다리고, 문은 그 목록을 내린다 | Accepted | 2026-12-29 |
| [0030](0030-abilities-are-data-and-units-carry-effects.md) | 기술은 데이터이고, 걸린 것은 유닛이 갖는다 | Accepted | 2026-12-29 |
| [0031](0031-research-shares-the-queue.md) | 연구는 훈련과 같은 대기열을 쓰고, 끝난 것은 플레이어가 갖는다 | Accepted | 2026-12-30 |
| [0032](0032-hud-and-picture-sizes.md) | HUD는 설계 단위로 그리고, 그림의 배율은 규칙과 떨어진 데이터에 둔다 | Accepted | 2026-12-30 |
| [0033](0033-one-way-for-each-race.md) | 건물의 복구, 유닛의 회복, 채집은 종족마다 하나씩이고 데이터에 적는다 | Accepted | 2026-12-30 |
| [0034](0034-who-plays-is-an-alliance-per-place.md) | 누구와 싸우는지는 맵의 자리마다 적은 동맹 번호다. 0이면 자리가 빈다 | Accepted | 2026-12-30 |
| [0035](0035-high-ground-is-a-level-per-cell.md) | 언덕은 칸마다 적은 층이고, 절벽은 로더가 세운다. 아래에서는 위가 보이지 않는다 | Accepted | 2026-12-30 |
| [0036](0036-cells-of-32-and-footprints-of-the-pictures.md) | 맵의 한 칸은 32px이고, 건물은 그림에서 땅에 닿는 만큼 칸을 차지한다 | Accepted | 2026-12-31 |
| [0037](0037-only-our-own-pictures.md) | 게임에는 직접 만든 그림만 두고, 경로는 프로젝트 폴더에서 센다 | Accepted | 2027-01-01 |

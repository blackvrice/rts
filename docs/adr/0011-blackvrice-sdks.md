# ADR-0011. 범용 기반 코드를 blackvrice SDK 로 교체한다 (Axiontela · Sonoryta)

- 상태: **Accepted**
- 날짜: 2026-12-23
- 관련: [03. 결정론 규약](../03-DETERMINISM.md), [11. 빌드와 배포](../11-BUILD-AND-RELEASE.md), [ADR-0010](0010-pathfinding-strategy.md)

## 맥락

스레드 풀, 해시, 파일 쓰기, 오디오 재생처럼 게임 규칙과 무관한 코드를 이 저장소가 직접 들고 있었다.
같은 일을 하는 SDK 가 blackvrice GitHub 에 따로 있고, 자체 테스트를 갖고 있다.

## 결정

**동작을 바꾸지 않고 교체할 수 있는 것만 교체한다.** 판정 기준은 worldHash 동일이다.

| 기존 | 교체 | 비고 |
|---|---|---|
| `core/thread/ThreadPool` + `std::latch` | `axiontela::JobSystem` + `JobGroup` | 적용 순서는 그대로 요청 순서 |
| 자체 `fnv1a64`, FNV 상수 | `axiontela/utility/Fnv1a.hpp` | SDK 쪽에서 동결된 함수 |
| 세이브 · 리플레이의 `std::ofstream` | `axiontela::io::writeFileAtomic` | 쓰다 죽어도 기존 파일이 남는다 |
| `SfmlAudioManager` (SFML Audio) | `SonorytaAudioManager` (Sonoryta) | SFML Audio 의존이 사라진다 |

SDK 는 `cmake/RtsSdks.cmake` 에서 커밋 해시로 고정해 **소스로** 받는다.
배포된 바이너리 패키지는 MSVC 용뿐이고 이 게임은 MinGW 로 빌드하기 때문이다.

## 교체하지 않은 것

| SDK | 이유 |
|---|---|
| Navoryta (경로 탐색) | 동점 처리와 비용 계산이 달라 경로 = worldHash 가 바뀐다. ADR-0010 과 함께 게임 변경으로 다뤄야 한다 |
| Serivexa (JSON) | 코드 약 150곳이 nlohmann 의 `value(key, 기본값)` 에 기대고, float 표기가 세이브 왕복(D2)에 직접 닿는다 |
| Tiloryta (타일맵) | Tiled **JSON** 만 읽는다. 현재 맵은 `.tmx` |
| Cytoryta (ECS) | ADR-0003 이 전면 ECS 를 채택하지 않기로 했다 |
| Graphoryta · Afferoryta · Interforyta | 창 · 렌더 · HUD 가 SFML/ImGui 에 묶여 있어 부분 교체가 안 된다 |
| Axiontela `Fnv1a64::u64le` (worldHash) | 바이트 단위라 현재의 64비트 워드 단위 혼합과 값이 다르다. 상수만 공유한다 |

## 포기한 것

- **OGG 재생.** Sonoryta 0.1 은 WAV 만 읽는다. 현재 `assets/audio/` 에 음원이 없어 잃는 파일은 없다.
- 첫 구성에 네트워크가 필요하다. 오프라인이면 `FETCHCONTENT_SOURCE_DIR_AXIONTELA` / `_SONORYTA` 로 로컬 체크아웃을 가리킨다.
- SDK 는 0.x 라 MINOR 마다 API 가 바뀔 수 있다. 그래서 커밋을 고정한다.

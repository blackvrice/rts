# ADR-0012. SFML 과 Dear ImGui 를 Interforyta(GraphicsUI) 로 교체한다

- 상태: **Accepted**
- 날짜: 2026-12-23
- 관련: [ADR-0011](0011-blackvrice-sdks.md) (Graphoryta · Interforyta 를 보류했던 결정을 이 문서가 바꾼다), [02. 아키텍처](../02-ARCHITECTURE.md)

## 맥락

창 · 월드 · HUD 가 SFML 과 ImGui 의 같은 OpenGL 컨텍스트에 묶여 있어 하나만 바꿀 수 없었다.
SFML 은 이 툴체인용으로 직접 빌드해 `RTS_LIBS_DIR` 에 두어야 했다.

Interforyta 만으로는 SFML 을 대신하지 못한다. UI 렌더러라서 창 · 입력을 앱에 맡기고,
이미지를 회전 · 반전하거나 원을 그리지 못하며, 안개에 필요한 지우기 블렌드가 없다.
대신 앱이 만든 Graphoryta 장치와 텍스처를 받아 함께 쓸 수 있다.

## 결정

`platform/sfml` 을 통째로 없애고 역할별로 나눈다. `core` 와 `game` 의 동작은 바꾸지 않는다.

| 기존 | 교체 |
|---|---|
| `sf::RenderWindow` 의 창 · 이벤트 | Win32 API (`platform/win32`) |
| SFML 월드 그리기, 안개 | `SceneRenderer` (Graphoryta, D3D12) |
| `sf::Text`, ImGui HUD | Interforyta DisplayList (`UiCanvas`, `HudWidgets`, `HudOverlay`) |
| `sf::Texture`, `sf::Image` | Imagoryta 디코드 + Graphoryta 텍스처 |

월드와 안개 마스크는 오프스크린 텍스처에 그리고, Interforyta 가 월드 · 라벨 · 안개 순으로 깔고
그 위에 UI 를 그린다. 장치가 하나라 복사가 없다.

## 결과

- 외부 라이브러리를 미리 설치할 필요가 없다. 첫 구성에 네트워크만 있으면 된다.
- 렌더링이 Windows · Direct3D 12 전용이 된다. 창 코드도 Win32 전용이다.
- 화면 갱신이 vsync 에 맞춰진다. 가장자리 스크롤은 프레임당 8px 이라 속도가 주사율에 비례한다.
- HUD 의 둥근 모서리(1~3px)는 각지게, 글꼴은 ImGui 기본 비트맵에서 Segoe UI 로 바뀐다.
- 에디터([07](../07-EDITOR.md))가 전제하던 ImGui 위젯(여러 줄 입력 등)은 쓸 수 없다.
- Graphoryta 의 GCC 컴파일 오류 한 줄은 `cmake/patches/` 가 고친다. 상류에 반영되면 지운다.

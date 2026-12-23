# ADR-0004. 타입을 enum 대신 문자열 id 핸들로 표현한다

- 상태: **Accepted**
- 날짜: 2026-09-21
- 관련: [06. 데이터 스키마](../06-DATA-SCHEMA.md), [ADR-0003](0003-composition-not-ecs.md)

## 맥락

유닛·건물·자원 타입이 C++ enum입니다.

```cpp
// core/model/UnitType.hpp
enum class UnitType { Marine, Warrior, Archer, Worker };
```

`DataRegistry`의 저장소가 전부 enum 키이고, 문자열 id는 enum으로 가는 **별칭**일 뿐입니다.

```cpp
std::unordered_map<UnitType, UnitStaticData> m_units;
std::unordered_map<std::string, UnitType>    m_unitIds;   // 별칭
```

결과: **기존 타입의 스탯은 데이터로 바꿀 수 있지만, 새 타입을 추가할 수 없습니다.**
`units.json`에 `"knight"`를 추가해도 대응하는 enum 값이 없어 무시됩니다.

이것이 요구사항 1("맵이 Unit Setting을 소유한다")을 막는 가장 큰 단일 블로커입니다.

## 결정

**문자열 id를 인터닝한 핸들 `TypeId`로 전환하고 enum을 제거합니다.**

```cpp
// core/type/TypeId.hpp
class TypeId {
public:
    static TypeId intern(std::string_view id);
    static std::optional<TypeId> find(std::string_view id);
    std::string_view str() const noexcept;
    uint32_t index() const noexcept;      // 런타임 배열 인덱싱 전용
    uint64_t stableHash() const noexcept; // FNV-1a(str) — worldHash에는 이것만
    bool operator==(const TypeId&) const = default;
private:
    uint32_t m_index { 0 };
};
```

그리고 **enum 비교를 데이터 질의로 치환**합니다.

```cpp
// before
if (unit.unitType() == UnitType::Worker) { ... }
// after
if (unit.staticData().canGather) { ... }
```

## 근거

```text
1. 맵/데이터가 새 타입을 정의할 수 있게 된다. 요구사항 1의 전제.

2. 문자열 비교 비용을 피한다.
   인터닝된 핸들이므로 비교·해싱이 uint32 연산이다.

3. 직렬화는 문자열로 한다.
   세이브/리플레이/맵 파일에 인덱스를 쓰면 룰셋이 바뀔 때 전부 깨진다.

4. enum 비교를 지우는 과정이 곧 역할(능력) 설계다.
   각 enum 분기를 "이 코드가 실제로 알고 싶었던 것"으로 번역하면
   StaticData에 추가할 속성 목록이자 추출할 컴포넌트 목록(ADR-0003)이 나온다.
```

### 이미 좋은 선례가 있습니다

`BuildingStaticData::isDropOff`는 "타운홀인가"가 아니라 "반납 지점인가"를 묻습니다.
나머지 분기도 전부 이 형태로 바꿉니다.

## 결정론상 가장 중요한 규칙

```text
worldHash()에는 index()가 아니라 stableHash()를 넣는다.
```

인터닝 순서는 **맵 로드 순서·파일 나열 순서에 따라 달라집니다.**
`index()`를 해시에 넣으면 같은 게임 상태가 기기마다 다른 해시를 냅니다.

같은 이유로 `data/`를 훑어 로드할 때 **반드시 파일명으로 정렬**합니다
([03](../03-DETERMINISM.md) 4.5).

## 결과

### 얻는 것

- 새 유닛을 `units.json`에 추가하는 것만으로 게임에 등장 (재컴파일 없음).
- 맵의 룰셋 오버레이가 의미를 가짐.
- 코드에서 콘텐츠 지식이 빠짐 (AI가 `barracks`를 코드로 알지 않게 됨).

### 포기하는 것

- **컴파일 타임 검사를 잃습니다.** 오타 난 id는 런타임 에러입니다.
  → 로더의 참조 무결성 검사([06](../06-DATA-SCHEMA.md) 9장)로 보완합니다.
- **switch의 망라성 검사를 잃습니다.** enum switch에서 케이스를 빠뜨리면 컴파일러가 경고했지만,
  데이터 질의에는 그런 장치가 없습니다.
  → 애초에 타입별 분기를 없애는 것이 목적이므로 큰 손실은 아닙니다.
- 디버거에서 `UnitType::Warrior` 대신 숫자가 보입니다. → `str()`로 확인합니다.

### 비용

이것이 **이 프로젝트에서 가장 큰 단일 리팩터링**입니다.
`GameLogicManager.cpp`(105 KB)와 `Unit.cpp`(45 KB) 전반에 enum 분기가 흩어져 있습니다.

전환 순서:

```text
1. TypeId 도입. enum은 남겨두고 양방향 매핑.
2. DataRegistry를 TypeId 키로. enum 오버로드는 얇은 어댑터로 유지.
3. 능력 질의 치환 — 역할 하나 = 커밋 하나. 커밋마다 해시 검증.
4. 모델 멤버를 TypeId로 교체.
5. seedDefaults()를 data/rulesets/core/*.json으로 이관.
6. enum과 어댑터 제거.
```

**어댑터를 유지하는 것이 핵심입니다.** 절반만 전환된 상태에서도 게임이 돌아가므로,
중간에 멈춰도 손실이 없습니다.

## 대안

### A. 현 상태 유지 (enum + 문자열 별칭)

- 구현량 0
- 맵이 유닛을 추가할 수 없음 → 요구사항 1 불가
- 기각

### B. 문자열을 직접 키로 사용 (`std::string`)

- 구현이 가장 단순
- 비교·해싱 비용이 매 틱 발생, 메모리 단편화
- `worldHash`는 문자열 해시를 쓰면 되므로 결정론은 오히려 안전
- 기각 사유: 시뮬레이션 핫 경로(타겟 선택, 충돌)에서 문자열 비교가 돈다.
  인터닝은 이 비용을 없애면서 직렬화만 문자열로 하는 절충이다.

### C. 컴파일 타임 해시만 사용 (`constexpr` FNV)

- 비교가 uint64 하나로 끝남
- 역방향(해시 → 문자열)이 불가능해 디버깅·에러 메시지가 최악
- 해시 충돌 시 조용히 망가짐
- 기각

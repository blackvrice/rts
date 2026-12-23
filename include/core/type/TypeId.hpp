#pragma once
//
// 문자열 id 로 식별되는 타입 핸들. C++ enum(UnitType, BuildingType, ResourceType)을
// 대체합니다 (docs/12-ROADMAP.md Phase 1.6, ADR-0004).
//
// 왜 필요한가:
//   enum 은 컴파일 시간에 고정됩니다. 맵이나 룰셋이 새 유닛을 추가할 수 없다는
//   뜻이고, 그것이 요구사항 1("맵이 Unit Setting 을 정한다")을 막는 마지막
//   구조적 장벽입니다 (02-ARCHITECTURE 9장 A1).
//
// ★ 결정론상 가장 중요한 한 줄 ★
//   worldHash 에는 index() 가 아니라 **stableHash() 만** 넣습니다.
//   index() 는 인터닝 순서 = 맵/룰셋 로드 순서에 따라 달라집니다. 같은 게임 상태가
//   로드 순서만 달라도 다른 해시를 내면 리플레이와 세이브 검증이 전부 무의미해집니다.
//   docs/03-DETERMINISM.md H2.
//
//   같은 이유로 **세이브·리플레이 파일에도 index() 를 쓰지 않습니다.** 문자열 id 를
//   씁니다. (지금 세이브 포맷이 raw enum index 를 쓰고 있어 순서를 바꾸면 옛 세이브가
//   조용히 깨집니다 — 13-ROLE-SURVEY 7장 9번에서 다룹니다.)
//
// 순회 금지:
//   내부 인덱스 맵은 unordered_map 입니다. 순회 순서가 비결정적이므로 **절대
//   순회하지 마십시오.** 전체 타입을 열거해야 하면 index() 0..count()-1 순서로
//   도십시오 — 그 순서는 인터닝 순서이며 한 프로세스 안에서 안정적입니다.
//   (프로세스 간에도 같으려면 로드 순서가 같아야 합니다. 그래서 해시에는 못 씁니다.)
//
// 수명:
//   인터닝된 id 는 프로세스가 끝날 때까지 삽니다. str() 이 돌려주는 string_view 는
//   그 저장소를 가리키며 무효화되지 않습니다 (deque 를 쓰므로 증가해도 주소가
//   안 바뀝니다).
//

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string_view>

namespace rts::core::type {
    class TypeId {
    public:
        static constexpr std::uint32_t kInvalidIndex = 0xFFFFFFFFu;

        // 기본 생성자는 **유효하지 않은** 핸들을 만든다. "아직 정해지지 않음"을
        // 표현할 수 있어야 optional 없이도 빈 상태를 다룰 수 있다.
        TypeId() = default;

        // id 를 등록하고 핸들을 돌려준다. 이미 있으면 같은 핸들을 돌려준다.
        // 빈 문자열은 유효하지 않은 핸들을 돌려준다.
        static TypeId intern(std::string_view id);

        // 등록된 id 만 찾는다. 없으면 nullopt — 데이터 검증에서 "모르는 id" 를
        // 조용히 만들어 버리지 않기 위해 intern 과 분리한다.
        static std::optional<TypeId> find(std::string_view id);

        // 지금까지 인터닝된 개수. index() 의 상한이다.
        static std::size_t count() noexcept;

        bool valid() const noexcept { return m_index != kInvalidIndex; }
        explicit operator bool() const noexcept { return valid(); }

        // 원래 문자열 id. 유효하지 않으면 빈 view.
        std::string_view str() const noexcept;

        // 런타임 배열 인덱싱 전용. 해시·저장·전송에 쓰지 마십시오.
        std::uint32_t index() const noexcept { return m_index; }

        // FNV-1a 64 of str(). worldHash 에 넣을 수 있는 유일한 표현.
        // 유효하지 않으면 0.
        std::uint64_t stableHash() const noexcept;

        friend bool operator==(TypeId a, TypeId b) noexcept { return a.m_index == b.m_index; }
        friend bool operator!=(TypeId a, TypeId b) noexcept { return a.m_index != b.m_index; }
        // 정렬용. 인터닝 순서지 알파벳 순서가 아니다 — 결정론적 출력을 원하면
        // str() 로 정렬하십시오.
        friend bool operator<(TypeId a, TypeId b) noexcept { return a.m_index < b.m_index; }

    private:
        explicit TypeId(const std::uint32_t index) noexcept : m_index(index) {}

        std::uint32_t m_index { kInvalidIndex };
    };

    // 문자열의 FNV-1a 64. TypeId::stableHash 와 GameWorld::worldHash 가 같은
    // 상수를 쓴다 (offset basis 0xcbf29ce484222325, prime 0x100000001b3).
    // 이 함수를 바꾸면 골든 해시가 전부 바뀝니다 — simVersion 을 올리십시오.
    constexpr std::uint64_t fnv1a64(const std::string_view s) noexcept {
        std::uint64_t h = 0xcbf29ce484222325ull;
        for (const char c : s) {
            h ^= static_cast<std::uint8_t>(c);
            h *= 0x100000001b3ull;
        }
        return h;
    }
}

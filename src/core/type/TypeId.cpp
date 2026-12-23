#include "core/type/TypeId.hpp"

#include <deque>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

namespace rts::core::type {
    namespace {
        // 프로세스 전역 인터닝 표.
        //
        // 로드 중에 쓰이고(intern) 시뮬레이션 중에는 읽기만 합니다(str/stableHash).
        // 뮤텍스는 자료구조를 지키기 위한 것이고, 결정론과는 무관합니다 — 인터닝
        // **순서**가 결정론적이면(로드 순서가 같으면) 결과도 같습니다.
        //
        // names 가 deque 인 이유: 증가해도 기존 원소의 주소가 바뀌지 않아야
        // str() 이 돌려준 string_view 가 무효화되지 않습니다. vector 는 재할당 시
        // 전부 무효화됩니다.
        struct InternTable {
            std::mutex mutex;
            std::deque<std::string> names;
            std::vector<std::uint64_t> hashes;
            // ★ 이 맵을 순회하지 마십시오 — 순서가 비결정적입니다.
            //   전체 열거는 index 0..count()-1 로 하십시오.
            std::unordered_map<std::string_view, std::uint32_t> byName;
        };

        InternTable& table() {
            static InternTable t;
            return t;
        }
    }

    TypeId TypeId::intern(const std::string_view id) {
        if (id.empty()) {
            return TypeId {};
        }
        auto& t = table();
        std::lock_guard lock(t.mutex);
        if (const auto it = t.byName.find(id); it != t.byName.end()) {
            return TypeId { it->second };
        }
        const auto index = static_cast<std::uint32_t>(t.names.size());
        // 문자열을 먼저 소유한 뒤, 그 사본을 가리키는 view 를 키로 쓴다.
        // 호출자가 넘긴 view 는 이 함수가 끝나면 사라질 수 있다.
        t.names.emplace_back(id);
        t.hashes.push_back(fnv1a64(t.names.back()));
        t.byName.emplace(std::string_view { t.names.back() }, index);
        return TypeId { index };
    }

    std::optional<TypeId> TypeId::find(const std::string_view id) {
        if (id.empty()) {
            return std::nullopt;
        }
        auto& t = table();
        std::lock_guard lock(t.mutex);
        if (const auto it = t.byName.find(id); it != t.byName.end()) {
            return TypeId { it->second };
        }
        return std::nullopt;
    }

    std::size_t TypeId::count() noexcept {
        auto& t = table();
        std::lock_guard lock(t.mutex);
        return t.names.size();
    }

    std::string_view TypeId::str() const noexcept {
        if (!valid()) {
            return {};
        }
        auto& t = table();
        std::lock_guard lock(t.mutex);
        if (m_index >= t.names.size()) {
            return {};
        }
        return t.names[m_index];
    }

    std::uint64_t TypeId::stableHash() const noexcept {
        if (!valid()) {
            return 0;
        }
        auto& t = table();
        std::lock_guard lock(t.mutex);
        if (m_index >= t.hashes.size()) {
            return 0;
        }
        return t.hashes[m_index];
    }
}

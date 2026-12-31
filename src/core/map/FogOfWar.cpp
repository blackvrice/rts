#include "core/map/FogOfWar.hpp"
#include <algorithm>
#include <cstdlib>

namespace rts::core::map {

    void FogOfWar::init(int w, int h) {
        m_width = w;
        m_height = h;
        m_states.assign(static_cast<std::size_t>(w * h), State::Unexplored);
    }

    void FogOfWar::resetVisible() {
        for (auto& s : m_states) {
            if (s == State::Visible) {
                s = State::Explored;
            }
        }
    }

    template<typename Reveal>
    void FogOfWar::eachRowInCircle(const int cx, const int cy, const int radius, const Reveal& reveal) {
        if (radius < 0) return;
        const long long r2 = static_cast<long long>(radius) * radius;
        for (int y = std::max(0, cy - radius); y <= std::min(m_height - 1, cy + radius); ++y) {
            const long long dy = y - cy;
            for (int x = std::max(0, cx - radius); x <= std::min(m_width - 1, cx + radius); ++x) {
                const long long dx = x - cx;
                if (dx * dx + dy * dy <= r2) reveal(static_cast<std::size_t>(y * m_width + x));
            }
        }
    }

    void FogOfWar::revealLowInCircle(const int cx, const int cy, const int radius, const std::vector<Level>& levels) {
        if (levels.size() != m_states.size()) return revealCircle(cx, cy, radius);
        eachRowInCircle(cx, cy, radius, [&](const std::size_t cell) {
            if (levels[cell] != Level::High) m_states[cell] = State::Visible;
        });
    }

    void FogOfWar::revealCircle(int cx, int cy, int radius) {
        if (m_width <= 0 || m_height <= 0) return;
        if (radius < 0) return;

        const long long r2 = static_cast<long long>(radius) * radius;
        const int farthestX = std::max(std::abs(cx), std::abs((m_width - 1) - cx));
        const int farthestY = std::max(std::abs(cy), std::abs((m_height - 1) - cy));
        const long long farthestCornerSq =
            static_cast<long long>(farthestX) * farthestX +
            static_cast<long long>(farthestY) * farthestY;
        if (r2 >= farthestCornerSq) {
            std::fill(m_states.begin(), m_states.end(), State::Visible);
            return;
        }

        eachRowInCircle(cx, cy, radius, [this](const std::size_t cell) { m_states[cell] = State::Visible; });
    }

    FogOfWar::State FogOfWar::get(int x, int y) const noexcept {
        if (x < 0 || x >= m_width || y < 0 || y >= m_height) {
            return State::Unexplored;
        }
        return m_states[static_cast<std::size_t>(y * m_width + x)];
    }

} // namespace rts::core::map

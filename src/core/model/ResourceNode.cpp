#include "core/model/ResourceNode.hpp"

#include "core/data/DataRegistry.hpp"

#include <algorithm>
#include <string>

namespace rts::core::model {
    type::TypeId ResourceNode::typeId() const noexcept {
        return ::rts::core::data::DataRegistry::global().resource(m_type).typeId;
    }

    ResourceNode::ResourceNode(
        Vector2D pos,
        ResourceType type,
        int totalAmount,
        int gatherAmount,
        float gatherDurationSeconds,
        int maxGatherers,
        int depletedGatherAmount,
        bool needsExtractor)
        : m_position(pos)
        , m_type(type)
        , m_totalAmount(totalAmount)
        , m_remaining(totalAmount)
        , m_gatherAmount(gatherAmount)
        , m_gatherDurationSeconds(gatherDurationSeconds)
        , m_maxGatherers(maxGatherers)
        , m_depletedGatherAmount(depletedGatherAmount)
        , m_needsExtractor(needsExtractor) {}

    bool ResourceNode::tryGather(int& amountOut) {
        if (isDepleted()) {
            m_reservedGatherers.clear();
            amountOut = 0;
            return false;
        }
        // The last full load may be smaller than what an empty node goes on yielding.
        amountOut = std::max(std::min(m_remaining, m_gatherAmount), m_depletedGatherAmount);
        m_remaining = std::max(0, m_remaining - amountOut);
        if (isDepleted()) {
            m_reservedGatherers.clear();
        }
        return true;
    }

    ResourceNode::Drawn ResourceNode::draw(const int takes, const int gives) {
        if (isDepleted()) return {};
        const int taken = std::min(m_remaining, takes);
        if (taken == 0) return { .given = m_depletedGatherAmount };
        m_remaining -= taken;
        if (isDepleted()) m_reservedGatherers.clear();
        const int given = taken * gives / takes;
        return { .given = given, .lost = taken - given };
    }

    void ResourceNode::addToCrew(const int teamId) {
        const auto crew = std::ranges::find(m_crews, teamId, &std::pair<int, int>::first);
        if (crew != m_crews.end()) ++crew->second;
        else m_crews.emplace_back(teamId, 1);
    }

    int ResourceNode::crewOf(const int teamId) const noexcept {
        const auto crew = std::ranges::find(m_crews, teamId, &std::pair<int, int>::first);
        return crew == m_crews.end() ? 0 : crew->second;
    }

    int ResourceNode::reservedGathererCount() const noexcept {
        return static_cast<int>(m_reservedGatherers.size());
    }

    bool ResourceNode::hasRoomFor(const IGameElement& worker) const {
        return !isDepleted() && isOpenTo(worker.getTeamId()) &&
               (reservedGathererCount() < m_maxGatherers || hasGatherReservation(worker));
    }

    bool ResourceNode::reserveGatherSlot(const IGameElement& worker) {
        if (!hasRoomFor(worker)) {
            return false;
        }
        if (!hasGatherReservation(worker)) {
            m_reservedGatherers.push_back(&worker);
        }
        return true;
    }

    void ResourceNode::releaseGatherSlot(const IGameElement& worker) {
        const auto it = std::remove(
            m_reservedGatherers.begin(),
            m_reservedGatherers.end(),
            &worker
        );
        m_reservedGatherers.erase(it, m_reservedGatherers.end());
    }

    bool ResourceNode::hasGatherReservation(const IGameElement& worker) const {
        return std::find(
            m_reservedGatherers.begin(),
            m_reservedGatherers.end(),
            &worker
        ) != m_reservedGatherers.end();
    }

    std::string ResourceNode::displayName() const {
        return m_type == ResourceType::Gold ? "Gold Mine" : "Mana Vein";
    }
}

#include "game/game/systems/SelectionSystem.hpp"

#include <algorithm>
#include <optional>
#include <vector>

#include <core/model/Flight.hpp>
#include <core/model/IGameElement.hpp>
#include <core/model/Rect.hpp>
#include <core/model/Unit.hpp>
#include <core/world/GameWorld.hpp>

#include "game/game/systems/GameplayQueries.hpp"

namespace rts::core::manager {
    namespace {
        // A select area smaller than this counts as a click (point pick) rather
        // than a drag box.
        constexpr float kClickThreshold = 6.0f;

        // The best hit of a click among the elements it was offered.
        template <typename Element>
        struct BestHit {
            std::shared_ptr<Element> element;
            std::optional<queries::ClickHit> hit;

            void offer(const std::shared_ptr<Element>& candidate, const queries::ClickHit& candidateHit) {
                if (!hit || candidateHit < *hit) {
                    hit = candidateHit;
                    element = candidate;
                }
            }
        };

        bool isLiveUnit(const std::shared_ptr<model::IElement>& element) {
            return std::dynamic_pointer_cast<model::Unit>(element) != nullptr;
        }
    }

    void SelectionSystem::clear() {
        for (const auto& weak : m_selectedElements) {
            if (auto element = weak.lock()) {
                element->setSelected(false);
            }
        }

        m_selectedElements.clear();
    }

    void SelectionSystem::selectElement(model::IGameElement& element) {
        element.setSelected(true);
        m_selectedElements.push_back(element.weak_from_this());
    }

    void SelectionSystem::addSelectedElement(model::IGameElement& element) {
        selectElement(element);
    }

    void SelectionSystem::applySelection(
        const std::vector<std::shared_ptr<model::IGameElement>>& chosen,
        const bool additive,
        const bool toggle) {
        if (!additive) {
            clear();
        }

        const auto alreadySelected = [this](const model::IGameElement* e) {
            for (const auto& weak : m_selectedElements) {
                if (weak.lock().get() == e) return true;
            }
            return false;
        };

        for (const auto& element : chosen) {
            if (!element) {
                continue;
            }
            if (alreadySelected(element.get())) {
                if (additive && toggle) {
                    // Shift-click an already-selected element to deselect it.
                    element->setSelected(false);
                    std::erase_if(m_selectedElements, [&](const auto& weak) {
                        return weak.lock().get() == element.get();
                    });
                }
                continue;
            }
            if (m_selectedElements.size() >= kMaxSelection) {
                break;
            }
            element->setSelected(true);
            m_selectedElements.push_back(element);
        }
    }

    void SelectionSystem::selectInArea(const world::GameWorld& world, const model::Rect& area,
                                       const bool additive) {
        const bool isClick =
            area.width() < kClickThreshold && area.height() < kClickThreshold;

        if (isClick) {
            // Point pick: the element whose picture is under the cursor, preferring the
            // player's own units, then any unit, then a building/resource.
            const model::Vector2D point {
                (area.left() + area.right()) * 0.5f,
                (area.top() + area.bottom()) * 0.5f
            };
            BestHit<model::IGameElement> playerUnit, anyUnit, other;

            for (const auto& element : world.getElements()) {
                auto ge = std::dynamic_pointer_cast<model::IGameElement>(element);
                if (!ge || ge->getAction() == model::ActionType::Dead || queries::isBuiltOver(*ge)) {
                    continue;
                }
                const auto hit = queries::clickHit(*ge, point);
                if (!hit.isOnPicture()) {
                    continue;
                }
                if (isLiveUnit(element)) {
                    anyUnit.offer(ge, hit);
                    if (ge->getTeamId() == world.localPlayerId()) {
                        playerUnit.offer(ge, hit);
                    }
                } else {
                    other.offer(ge, hit);
                }
            }

            auto target = playerUnit.element ? playerUnit.element
                        : anyUnit.element ? anyUnit.element
                        : other.element;
            applySelection({ target }, additive, /*toggle=*/true);
            return;
        }

        // Drag box: units outrank buildings/resources, and the player's own units
        // outrank everything else.
        std::vector<std::shared_ptr<model::IGameElement>> units, playerUnits, others;
        for (const auto& element : world.getElements()) {
            auto ge = std::dynamic_pointer_cast<model::IGameElement>(element);
            if (!ge || ge->getAction() == model::ActionType::Dead || queries::isBuiltOver(*ge) ||
                !area.contains(model::shownPosition(*ge))) {
                continue;
            }
            if (isLiveUnit(element)) {
                units.push_back(ge);
                if (ge->getTeamId() == world.localPlayerId()) {
                    playerUnits.push_back(ge);
                }
            } else {
                others.push_back(ge);
            }
        }

        const auto& chosen = !playerUnits.empty() ? playerUnits
                           : !units.empty() ? units
                           : others;
        applySelection(chosen, additive, /*toggle=*/false);
    }

    void SelectionSystem::selectSameType(const world::GameWorld& world,
                                         const model::Vector2D& point, const bool additive) {
        // Resolve the unit under the cursor (prefer the player's own).
        BestHit<model::Unit> any, player;

        for (const auto& element : world.getElements()) {
            auto unit = std::dynamic_pointer_cast<model::Unit>(element);
            if (!unit || unit->getAction() == model::ActionType::Dead) {
                continue;
            }
            const auto hit = queries::clickHit(*unit, point);
            if (!hit.isOnPicture()) {
                continue;
            }
            any.offer(unit, hit);
            if (unit->getTeamId() == world.localPlayerId()) {
                player.offer(unit, hit);
            }
        }

        const auto anchor = player.element ? player.element : any.element;
        if (!anchor) {
            // Nothing to match: behave like a normal click.
            const model::Rect clickArea{ point, point };
            selectInArea(world, clickArea, additive);
            return;
        }

        const auto type = anchor->typeId();
        const int team = anchor->getTeamId();
        std::vector<std::shared_ptr<model::IGameElement>> matches;
        for (const auto& element : world.getElements()) {
            auto unit = std::dynamic_pointer_cast<model::Unit>(element);
            if (unit && unit->getAction() != model::ActionType::Dead &&
                unit->typeId() == type && unit->getTeamId() == team) {
                matches.push_back(unit);
            }
        }
        applySelection(matches, additive, /*toggle=*/false);
    }

    void SelectionSystem::selectArmy(const world::GameWorld& world) {
        SelectedList army;
        for (const auto& element : world.getElements()) {
            auto unit = std::dynamic_pointer_cast<model::Unit>(element);
            if (unit && unit->countsAsArmy() && unit->getTeamId() == world.localPlayerId() &&
                unit->getAction() != model::ActionType::Dead) {
                army.push_back(unit);
            }
        }
        if (!army.empty()) {
            replaceSelected(std::move(army));
        }
    }

    void SelectionSystem::replaceSelected(SelectedList selected) {
        clear();

        m_selectedElements = std::move(selected);
        for (const auto& weak : m_selectedElements) {
            if (auto element = weak.lock()) {
                element->setSelected(true);
            }
        }
    }

    const SelectionSystem::SelectedList& SelectionSystem::selected() const noexcept {
        return m_selectedElements;
    }

    SelectionSystem::SelectedList SelectionSystem::ownedBy(const int playerId) const {
        SelectedList own;
        for (const auto& weak : m_selectedElements) {
            if (const auto element = weak.lock(); element && element->getTeamId() == playerId) {
                own.push_back(weak);
            }
        }
        return own;
    }
}

#pragma once

// Read-only world lookups shared by the gameplay systems (economy, production,
// construction, combat, orders, AI, match rules). Extracted from
// GameLogicManager so each system can reuse them without owning the world.
// Every function iterates world elements in insertion order and returns the
// first/closest match, so results never depend on anything but the world.

#include <memory>
#include <optional>
#include <vector>

#include "core/data/UnitStaticData.hpp"
#include "core/model/PlayerResourceState.hpp"
#include "core/model/ResourceNode.hpp"
#include "core/model/Vector2D.hpp"
#include "core/model/WorkArea.hpp"
#include "core/tech/TechTreeValidator.hpp"
#include "core/world/WorldRuntimeServices.hpp"
#include "game/game/systems/SelectionSystem.hpp"

namespace rts::core::model {
    class Building;
    class IGameElement;
    class Unit;
}

namespace rts::core::world {
    class GameWorld;
}

namespace rts::core::data {
    struct BuildingStaticData;
    struct RaceStaticData;
}

namespace rts::core::manager::queries {
    // Radius around a clicked point within which an element counts as the
    // command target (also used for "enemy near the rally point").
    // A click on the picture of an element counts too, however far from its position.
    inline constexpr float kCommandPickRadius = 64.0f;
    inline constexpr float kCommandPickRadiusSq = kCommandPickRadius * kCommandPickRadius;

    inline float distanceSq(const model::Vector2D& a, const model::Vector2D& b) {
        const float dx = a.x - b.x;
        const float dy = a.y - b.y;
        return dx * dx + dy * dy;
    }

    // How well a click hits an element; the smaller one wins. Pictures reach far above the
    // position they stand on, so the picture counts and not the distance to that position.
    struct ClickHit {
        float fromPicture;   // to the middle of the picture, 0 along it
        float fromCenterSq;  // to the position; decides between overlapping pictures

        bool isOnPicture() const noexcept;
        // Orders are more generous than selection: next to the target will do.
        bool isCommandTarget() const noexcept {
            return isOnPicture() || fromCenterSq <= kCommandPickRadiusSq;
        }
        auto operator<=>(const ClickHit&) const = default;
    };
    ClickHit clickHit(const model::IGameElement& element, const model::Vector2D& point);

    // A resource with a building on it: clicks, selection and orders go to the building.
    bool isBuiltOver(const model::IGameElement& element);

    // The resource that a building stands on to extract it, or null.
    std::shared_ptr<model::ResourceNode> resourceUnder(
        const world::GameWorld& world, const model::IGameElement& element);

    // Asks the world itself, so it also knows of a site that was ordered this very tick.
    bool hasBuildingOn(const world::GameWorld& world, const model::ResourceNode& node);

    // Live element of any kind that a click at `point` means, or null.
    std::shared_ptr<model::IGameElement> clickedElement(
        const world::GameWorld& world, const model::Vector2D& point);

    bool selectionContains(const SelectionSystem::SelectedList& selected,
                           const model::IGameElement* candidate);

    // Best hit live element at a clicked point, skipping already-selected ones
    // (except selected resource nodes, which workers still need as targets).
    std::shared_ptr<model::IGameElement> findCommandTargetAt(
        const world::GameWorld& world,
        const model::Vector2D& target,
        const SelectionSystem::SelectedList& selected);

    // The team's building at a clicked point that has something to do for a worker. Units in
    // front of it do not matter.
    std::shared_ptr<model::Building> findBuildingToWorkOn(
        const world::GameWorld& world, int teamId, const model::Vector2D& point);

    // Live, finished buildings of the team that take resources.
    std::vector<std::shared_ptr<model::Building>> dropOffsOf(const world::GameWorld& world, int teamId);
    // Where a worker has to go to drop its cargo off there.
    model::WorkArea dropOffArea(const model::Building& building);

    // Closest drop-off, leaving out those that water or walls cut the worker off from.
    std::shared_ptr<model::Building> findClosestDropOffFor(
        const world::GameWorld& world, const model::Unit& worker);

    // Closest non-depleted node of the type that still has a free gather slot: as the
    // crow flies when nothing is in the way there, on foot otherwise. The worker will
    // go back and forth many times, so a node across a river is not close.
    std::shared_ptr<model::ResourceNode> findClosestAvailableResource(
        const world::GameWorld& world,
        model::ResourceNode::ResourceType type,
        const model::Unit& requester);

    // The node of the type closest to `point`, which is where the player wants the worker. It may
    // have no free slot.
    std::shared_ptr<model::ResourceNode> findResourceNear(
        const world::GameWorld& world,
        model::ResourceNode::ResourceType type,
        const model::Vector2D& point,
        const model::Unit& requester);

    // The closest one with a free slot.
    std::shared_ptr<model::ResourceNode> findAvailableResourceNear(
        const world::GameWorld& world,
        model::ResourceNode::ResourceType type,
        const model::Vector2D& point,
        const model::Unit& requester);

    // The race of a player, or the first one for the neutral side.
    const data::RaceStaticData& raceOf(const world::GameWorld& world, int playerId);

    // Buildings are looked up by role (isMainBuilding / producesArmy, both derived
    // from data) rather than by their id, so new buildings need no code here.

    // First live main building of the team. Unfinished ones count: a hall under
    // construction still keeps its owner in the match.
    std::shared_ptr<model::Building> findMainBuilding(const world::GameWorld& world, int teamId);

    // First live building of the team that trains army units.
    std::shared_ptr<model::Building> findArmyProducer(
        const world::GameWorld& world, int teamId, bool requireComplete = false);

    // The live main building of an enemy of playerId that is nearest to `from`, one that can be
    // walked to before any other (the AI's attack/rally target). Of equally near ones the one
    // on the left hand of whoever looks at the middle of the map: with a base in each corner
    // everybody then attacks somebody else.
    std::shared_ptr<model::Building> findNearestEnemyMainBuilding(
        const world::GameWorld& world, int playerId, const model::Vector2D& from);

    model::Vector2D middleOfMap(const world::GameWorld& world);

    int countMainBuildings(const world::GameWorld& world, int teamId);

    // A team's completed buildings for the TechTreeValidator.
    tech::TechState buildTechState(const world::GameWorld& world, int teamId);

    // True when every prerequisite of the building is completed for the team.
    bool hasBuildingRequirements(const world::GameWorld& world, int teamId,
                                 const data::BuildingStaticData& data);

    // What the player lacks to pay for it.
    world::OrderRefusal costRefusal(const model::PlayerResourceState& have, const model::Cost& cost);

    // Why the building's owner cannot train the unit, or begin the next step of the line of research,
    // there now, if anything stops them.
    // The HUD locks its buttons by the same answer the order gets.
    world::OrderRefusal trainRefusal(const world::GameWorld& world, const model::Building& building,
                                     type::TypeId unit);
    // What the building's owner pays for that order: the whole unit, or what comes on top of the
    // recruit it is made of there.
    model::Cost trainCost(const model::Building& building, const data::UnitStaticData& unit);
    // The units that go to the building, wait there or are trained there to become another kind.
    // How long a unit is trained for to become this kind.
    float conversionSeconds(type::TypeId target);
    // Those that will become another kind at the building, or null when there is nobody.
    std::shared_ptr<model::Unit> findAttunable(const world::GameWorld& world, const model::Building& building,
                                               type::TypeId target);
    std::vector<std::shared_ptr<model::Unit>> conversionsAt(const world::GameWorld& world,
                                                            const model::Building& building);
    // How many it has to do: the units in its queue and those that become another kind there.
    int ordersAt(const world::GameWorld& world, const model::Building& building);
    // The unit the building would turn into `kind` next: one of the kind it is made of, and for
    // other equipment then also one that has some already. Those that have nothing to do come first,
    // then the nearest. None that fights, sets itself up or is being converted already.
    std::shared_ptr<model::Unit> findConvertible(const world::GameWorld& world, const model::Building& building,
                                                 const data::UnitStaticData& kind);
    // How many others repair this machine or are on their way to it.
    int otherRepairers(const world::GameWorld& world, const model::Unit& machine, const model::Unit& except);
    // The same for putting up a building, before a site is chosen.
    world::OrderRefusal buildRefusal(const world::GameWorld& world, int teamId, type::TypeId building);

    // Of several selected, the one that puts up a building. It is the first in the world and not the
    // first the player picked: the HUD, which sees only the world, colours the site for the same one.
    std::shared_ptr<model::Unit> selectedBuilder(const world::GameWorld& world, int playerId);
    // Whether anybody selected can repair: builders buildings, others machines.
    bool selectionRepairs(const world::GameWorld& world, int playerId);

    // The first selected building of the world, whose buttons the HUD shows, and every other selected
    // one of its type. They train as one: a unit goes to the one with the least to do, and cancelling
    // takes the last one from the one with the most. Those two are null when no building is selected.
    std::vector<std::shared_ptr<model::Building>> selectedProducers(const world::GameWorld& world, int playerId);
    std::shared_ptr<model::Building> nextToTrain(const world::GameWorld& world, int playerId);
    std::shared_ptr<model::Building> nextToCancel(const world::GameWorld& world, int playerId);

    // The team's gatherers that stand around without an order, by ascending entity index.
    std::vector<std::shared_ptr<model::Unit>> idleWorkers(const world::GameWorld& world, int teamId);
}

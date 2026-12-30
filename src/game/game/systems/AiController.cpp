#include "game/game/systems/AiController.hpp"

#include <algorithm>
#include <map>
#include <optional>
#include <set>
#include <unordered_set>
#include <utility>
#include <vector>

#include "core/data/BuildingStaticData.hpp"
#include "core/data/DataRegistry.hpp"
#include "core/data/UnitStaticData.hpp"
#include "core/map/FogOfWar.hpp"
#include "core/model/Building.hpp"
#include "core/model/ResourceNode.hpp"
#include "core/model/Unit.hpp"
#include "core/sim/Fixed.hpp"
#include "core/world/GameWorld.hpp"
#include "core/world/WorldRuntimeServices.hpp"
#include "game/game/systems/BuildingMendSystem.hpp"
#include "game/game/systems/ConstructionSystem.hpp"
#include "game/game/systems/ConversionSystem.hpp"
#include "game/game/systems/EconomySystem.hpp"
#include "game/game/systems/FusionSystem.hpp"
#include "game/game/systems/GameplayQueries.hpp"
#include "game/game/systems/MovementSystem.hpp"
#include "game/game/systems/ProductionSystem.hpp"
#include "game/game/systems/RemainsSystem.hpp"
#include "game/game/systems/RiftSystem.hpp"
#include "game/game/systems/WalkGeometry.hpp"

namespace rts::core::manager {
    namespace {
        constexpr float kAiProduceInterval = 5.0f;   // build and train cadence
        constexpr float kAiGatherInterval = 3.0f;     // assign idle workers cadence
        constexpr float kAiDefenseInterval = 1.0f;    // tactical threat scan cadence
        constexpr float kAiWaveInterval = 45.0f;       // send a wave even if undersized
        // Workers it wants: as many as find a place at the mines near its hall, within these limits.
        constexpr int   kAiMinWorkers = 6;
        constexpr int   kAiMaxWorkers = 16;
        constexpr float kAiHomeRadius = 640.0f;
        // Armies are measured by what they cost, not by heads: a champion is worth four warriors.
        constexpr int   kAiWaveArmyValue = 450;        // launch once idle soldiers worth this much mass
        constexpr float kAiDefenseRadius = 420.0f;
        // Soldiers this close to the rally point count as gathered. Must cover the
        // whole crowd standing around it, or the outer ones are re-sent every tick.
        constexpr float kAiRallyRadius = 256.0f;
        // A house goes up while there is still room for this much food: the biggest unit
        // takes 8, and the others go on training while the house is being built.
        constexpr int   kAiSupplyMargin = 10;
        // Army it wants for each building that trains one before it puts up the next one.
        constexpr int   kAiArmyValuePerTier = 300;
        // Buildings may cost less than the soldiers they stand in the way of, so twice their price
        // is not enough to call it money to spare. This much gold has to be left as well.
        constexpr int   kAiSpareGold = 300;
        // So many of the building its first soldiers come from, once the gold piles up beside it.
        constexpr int   kAiMusterHalls = 2;
        // Units others are made of fight well for what they cost. It wants this many of them before
        // it turns any into something dearer.
        constexpr int   kAiBaseSoldiers = 8;
        // A kind may be this many ahead of the rarest one before it has to wait for it.
        constexpr int   kAiMixSlack = 2;
        // Mana to spare: at least this much, and half as much again as there is gold. Soldiers cost
        // mostly gold, so it would only pile up.
        constexpr int   kAiSpareMana = 200;
        // One worker in three mines mana, once there is a mine for it. The dearest units cost about a third as much mana as gold.
        constexpr int   kAiManaShare = 3;
        // With this much of one resource and less than that of the other, a worker changes over.
        // Else the gold piles up while everything that needs mana waits.
        constexpr int   kAiPlenty = 400;
        constexpr int   kAiShort = 100;

        constexpr int   kAiSoldiersPerHelper = 4;
        // Carts that bring home remains, and the army it wants before the first one.
        constexpr int   kAiCarts = 2;
        constexpr int   kAiArmyValuePerCart = 500;
        // Army it wants before it puts up a rift gate at the front, and how much food has to wait
        // before it opens it without an enemy there.
        constexpr int   kAiArmyValuePerGate = 500;
        constexpr int   kAiDescentFood = 8;
        // From the gate to where they come down: in front of it, and well within its reach.
        constexpr sim::Fixed kAiDescentDistance = sim::Fixed::fromInt(110);
        // Buildings below this share of their HP are repaired, at home and with nobody armed beside them.
        constexpr sim::Fixed kAiRepairBelow = sim::Fixed::fromInt(4) / sim::Fixed::fromInt(5);
        // So many go on gathering while others repair.
        constexpr int   kAiMinGatherers = 4;
        // Remains it wants to have before some go for anything but the army: the hall comes first.
        constexpr int   kAiRemainsForLaborer = 3;
        // Those who heal by themselves leave a fight below the first share and come back above the second.
        constexpr sim::Fixed kAiWithdrawBelow = sim::Fixed::fromInt(3) / sim::Fixed::fromInt(10);
        constexpr sim::Fixed kAiReturnAbove = sim::Fixed::fromInt(3) / sim::Fixed::fromInt(4);
        // Those who drink look for blood below this share.
        constexpr sim::Fixed kAiThirstyBelow = sim::Fixed::fromInt(3) / sim::Fixed::fromInt(5);
        // Below this share of its HP a unit goes back to be mended, when there is a place for that.
        constexpr float kAiMendBelow = 0.6f;

        // Whether paying `cost` leaves what is set aside. A resource the cost does not
        // touch is no reason to wait: soldiers that need no mana come when the mana is gone.
        bool leaves(const model::PlayerResourceState& have, const model::Cost& cost,
                    const model::Cost& reserved) {
            return (cost.gold == 0 || have.gold - cost.gold >= reserved.gold) &&
                   (cost.mana == 0 || have.mana - cost.mana >= reserved.mana);
        }

        // Places at the gold around the hall and in the mines the player has.
        int wantedWorkers(const world::GameWorld& world, const int teamId) {
            const auto hall = queries::findMainBuilding(world, teamId);
            if (!hall) return kAiMinWorkers;
            int places = 0;
            for (const auto& element : world.getElements()) {
                if (const auto node = std::dynamic_pointer_cast<model::ResourceNode>(element)) {
                    const bool open = node->type() == model::ResourceNode::ResourceType::Gold && node->remaining() > 0 &&
                        queries::distanceSq(node->getPosition(), hall->getPosition()) <= kAiHomeRadius * kAiHomeRadius;
                    places += open ? node->maxGatherers() : 0;
                } else if (const auto building = std::dynamic_pointer_cast<model::Building>(element);
                           building && building->getTeamId() == teamId) {
                    const auto vein = queries::resourceUnder(world, *building);
                    places += vein && vein->remaining() > 0 ? vein->maxGatherers() : 0;
                }
            }
            return std::clamp(places, kAiMinWorkers, kAiMaxWorkers);
        }

        // What it is, or what it is becoming.
        type::TypeId kindOf(const model::Unit& unit) {
            return unit.isConverting() ? unit.conversion()->target : unit.typeId();
        }

        // The part of its HP that a unit or a building still has.
        sim::Fixed hpShare(const auto& one) { return sim::Fixed::fromFloat(one.getHp()) / sim::Fixed::fromFloat(one.getMaxHp()); }

        // Heals by itself when it is left alone, and has yet to.
        bool isResting(const model::Unit& unit) {
            const auto& data = data::DataRegistry::global().unitOrDefault(unit.typeId());
            return data.recovery.any() && hpShare(unit) < kAiReturnAbove;
        }

        bool isArmedEnemyNear(const world::GameWorld& world, const int teamId, const model::Vector2D& at) {
            return std::ranges::any_of(world::queryRadius(world, at, kAiDefenseRadius), [&](const auto& other) {
                const auto unit = std::dynamic_pointer_cast<model::Unit>(other);
                return unit && unit->countsAsArmy() && unit->getAction() != model::ActionType::Dead &&
                       world.areEnemies(teamId, unit->getTeamId());
            });
        }

        // Calls `visit` with every soldier of the player that waits to be let out or is on its way.
        void forEachPact(const world::GameWorld& world, const int playerId, const auto& visit) {
            const auto& pacts = world.pacts(playerId);
            std::ranges::for_each(pacts.waiting, visit);
            std::ranges::for_each(pacts.coming, visit);
        }

        int valueOf(const type::TypeId kind) {
            const auto& registry = data::DataRegistry::global();
            const auto cost = registry.fullCost(registry.unitOrDefault(kind));
            return (cost.gold + cost.mana) / registry.unitOrDefault(kind).unitsPerOrder;
        }

        // What has to stand before the race can have everything it trains: the buildings that train
        // it, and whatever those and their units ask for. Of "A or B" only the first, and only when
        // none of them stands.
        std::set<type::TypeId> neededBuildings(const data::RaceStaticData& race, const std::set<type::TypeId>& owned) {
            const auto& registry = data::DataRegistry::global();
            std::set<type::TypeId> needed;
            std::vector<type::TypeId> open;
            for (const auto id : race.buildings) {
                if (registry.producesArmy(registry.buildingOrDefault(id))) open.push_back(id);
            }
            const auto ask = [&](const std::vector<data::AnyBuilding>& groups) {
                for (const auto& group : groups) {
                    const bool met = std::ranges::any_of(group, [&](const auto id) { return owned.contains(id); });
                    if (!met && !group.empty()) open.push_back(group.front());
                }
            };
            const auto trains = [&](const type::TypeId unit) {
                return std::ranges::any_of(race.buildings, [&](const auto id) {
                    return std::ranges::contains(registry.buildingOrDefault(id).produces, unit);
                });
            };
            // What its soldiers become in the field asks for buildings that train nobody.
            for (const auto kind : registry.fusions()) {
                const auto& fusion = registry.unitOrDefault(kind);
                if (trains(fusion.fusedFrom[0]) && trains(fusion.fusedFrom[1])) ask(fusion.requirement.requiredBuildings);
            }
            while (!open.empty()) {
                const auto id = open.back();
                open.pop_back();
                if (!needed.insert(id).second) continue;
                const auto& building = registry.buildingOrDefault(id);
                ask(building.requirements);
                for (const auto unit : building.produces) {
                    ask(registry.unitOrDefault(unit).requirement.requiredBuildings);
                }
            }
            return needed;
        }
    }

    void AiController::reset() {
        m_produceTimer = 0.f;
        m_gatherTimer = 0.f;
        m_waveTimer = 0.f;
        m_defenseTimer = 0.f;
        m_state = BuildOrderState::Opening;
        m_lastFeedbackState = BuildOrderState::Opening;
    }

    nlohmann::json AiController::toJson() const {
        return nlohmann::json {
            { "state", static_cast<int>(m_state) },
            { "produceTimer", m_produceTimer },
            { "gatherTimer", m_gatherTimer },
            { "waveTimer", m_waveTimer },
            { "defenseTimer", m_defenseTimer }
        };
    }

    void AiController::fromJson(const nlohmann::json& ai) {
        m_state = static_cast<BuildOrderState>(ai.value("state", 0));
        m_produceTimer = ai.value("produceTimer", 0.0f);
        m_gatherTimer = ai.value("gatherTimer", 0.0f);
        m_waveTimer = ai.value("waveTimer", 0.0f);
        m_defenseTimer = ai.value("defenseTimer", 0.0f);
        m_lastFeedbackState = m_state;
    }

    std::shared_ptr<model::Unit> AiController::findBuilder(
        const world::GameWorld& world, const int teamId) {
        std::shared_ptr<model::Unit> gathering;
        std::shared_ptr<model::Unit> carrying;
        for (const auto& element : world.getElements()) {
            auto unit = std::dynamic_pointer_cast<model::Unit>(element);
            if (!unit || unit->getTeamId() != teamId || !unit->canBuild()) {
                continue;
            }
            if (unit->getAction() == model::ActionType::Idle) {
                return unit;
            }
            if (unit->getAction() == model::ActionType::Gather) {
                auto& kept = unit->isReturningCargo() ? carrying : gathering;
                if (!kept) kept = unit;
            }
        }
        return gathering ? gathering : carrying;
    }

    int AiController::armyValue(
        const world::GameWorld& world, const int teamId, const bool idleOnly) {
        int value = 0;
        for (const auto& element : world.getElements()) {
            auto unit = std::dynamic_pointer_cast<model::Unit>(element);
            if (unit &&
                unit->getTeamId() == teamId &&
                unit->countsAsArmy() &&
                unit->getAction() != model::ActionType::Dead &&
                (!idleOnly || (unit->isWaitingForOrders() && !isResting(*unit)))) {
                value += valueOf(kindOf(*unit));
            }
        }
        if (!idleOnly) {
            forEachPact(world, teamId, [&value](const type::TypeId kind) { value += valueOf(kind); });
        }
        return value;
    }

    std::shared_ptr<model::Building> AiController::targetHall(const world::GameWorld& world) const {
        const auto ownHall = queries::findMainBuilding(world, m_playerId);
        return ownHall ? queries::findNearestEnemyMainBuilding(world, m_playerId, ownHall->getPosition()) : nullptr;
    }

    model::Vector2D AiController::rallyPoint(const world::GameWorld& world) const {
        const auto ownHall = queries::findMainBuilding(world, m_playerId);
        const auto target = targetHall(world);
        if (ownHall && target) {
            const auto a = ownHall->getPosition();
            const auto b = target->getPosition();
            return { a.x * 0.65f + b.x * 0.35f, a.y * 0.65f + b.y * 0.35f };
        }
        return ownHall ? ownHall->getPosition() : model::Vector2D{ 0.0f, 0.0f };
    }

    const data::BuildingStaticData* AiController::nextBuilding(const world::GameWorld& world) const {
        const auto& registry = data::DataRegistry::global();
        // Sites count as well: what is on its way must not be ordered twice.
        std::set<type::TypeId> owned;
        int supply = 0;
        int armyBuildings = 0;
        std::map<type::TypeId, int> standing;  // of each kind, to look up only
        for (const auto& element : world.getElements()) {
            const auto building = std::dynamic_pointer_cast<model::Building>(element);
            if (!building || building->getTeamId() != m_playerId ||
                building->getAction() == model::ActionType::Dead) {
                continue;
            }
            owned.insert(building->typeId());
            ++standing[building->typeId()];
            supply += registry.buildingOrDefault(building->typeId()).providesSupply;
            armyBuildings += building->producesArmy() ? 1 : 0;
        }

        // The first building of its race that does the job and can go up now.
        const auto firstOf = [&](const auto& wanted) -> const data::BuildingStaticData* {
            for (const auto id : queries::raceOf(world, m_playerId).buildings) {
                const auto* candidate = registry.building(id);
                if (candidate && wanted(*candidate) &&
                    queries::hasBuildingRequirements(world, m_playerId, *candidate)) {
                    return candidate;
                }
            }
            return nullptr;
        };
        const auto unownedArmyBuilding = [&](const data::BuildingStaticData& building) {
            return registry.producesArmy(building) && !owned.contains(building.typeId);
        };
        const auto needed = neededBuildings(queries::raceOf(world, m_playerId), owned);
        const auto unownedNeeded = [&](const data::BuildingStaticData& building) {
            return needed.contains(building.typeId) && !owned.contains(building.typeId);
        };

        if (armyBuildings == 0) {
            return firstOf(unownedArmyBuilding);
        }

        const auto resources = world.playerResources(m_playerId);
        if (supply < model::kMaxFoodCapacity && supply - resources.foodUsed < kAiSupplyMargin) {
            const auto* house = firstOf([](const data::BuildingStaticData& building) {
                return building.providesSupply > 0 && !building.isMainBuilding;
            });
            if (house) return house;
        }

        // Most of what comes next costs mana, and that has to be mined first.
        const auto* mine = firstOf([](const data::BuildingStaticData& building) {
            return building.extracts.has_value();
        });
        if (mine && nextVein(world, *mine)) return mine;

        const auto* gate = firstOf([&](const data::BuildingStaticData& building) {
            return building.descent.any() && !owned.contains(building.typeId);
        });
        if (gate && armyValue(world, m_playerId, false) >= kAiArmyValuePerGate) return gate;

        // One building makes one soldier at a time. When those are cheap it cannot spend what comes
        // in, so with enough for another one and a soldier on top, there is another one.
        const auto* first = firstOf([&](const data::BuildingStaticData& building) {
            return registry.producesArmy(building);
        });
        if (first && standing[first->typeId] < kAiMusterHalls) {
            int soldier = 0;
            for (const auto unit : first->produces) {
                soldier = std::max(soldier, registry.unitOrDefault(unit).goldCost);
            }
            if (resources.gold >= first->goldCost + soldier) return first;
        }

        const auto* next = firstOf(unownedNeeded);
        if (!next) {
            return nullptr;
        }
        // Soldiers first, or an early attack finds nobody at home. With money to spare it
        // does not wait for them.
        const auto cost = next->cost();
        const bool rich = resources.gold >= cost.gold + std::max(cost.gold, kAiSpareGold) &&
                          resources.mana >= cost.mana * 2;
        const bool defended =
            armyValue(world, m_playerId, false) >= kAiArmyValuePerTier * armyBuildings;
        return rich || defended ? next : nullptr;
    }

    std::shared_ptr<model::ResourceNode> AiController::nextVein(
        const world::GameWorld& world, const data::BuildingStaticData& mine) const {
        const auto hall = queries::findMainBuilding(world, m_playerId);
        if (!hall) return nullptr;
        for (const auto& element : world.getElements()) {
            const auto building = std::dynamic_pointer_cast<model::Building>(element);
            if (!building || building->getTeamId() != m_playerId ||
                building->getAction() == model::ActionType::Dead) {
                continue;
            }
            // One mine has room for as many workers as it sends there.
            const auto node = queries::resourceUnder(world, *building);
            if (node && node->remaining() > 0) return nullptr;
        }

        const auto enemyHall = queries::findNearestEnemyMainBuilding(world, m_playerId, hall->getPosition());
        std::shared_ptr<model::ResourceNode> nearest;
        float nearestSq = 0.0f;
        for (const auto& element : world.getElements()) {
            auto node = std::dynamic_pointer_cast<model::ResourceNode>(element);
            if (!node || node->type() != *mine.extracts || node->remaining() <= 0) continue;
            const auto at = node->getPosition();
            const float away = queries::distanceSq(at, hall->getPosition());
            if ((nearest && away >= nearestSq) ||
                (enemyHall && queries::distanceSq(at, enemyHall->getPosition()) < away) ||
                queries::hasBuildingOn(world, *node)) {
                continue;
            }
            // Not into the arms of the enemy, or it would send one worker after the other.
            if (isArmedEnemyNear(world, m_playerId, at)) continue;
            nearest = std::move(node);
            nearestSq = away;
        }
        return nearest;
    }

    void AiController::startBuilding(
        world::GameWorld& world, MovementSystem& movement, ProductionSystem& production,
        const data::BuildingStaticData& data) const {
        const auto builder = findBuilder(world, m_playerId);
        const auto hall = queries::findMainBuilding(world, m_playerId);
        if (!builder || !hall) {
            return;
        }
        if (data.extracts) {
            if (const auto vein = nextVein(world, data)) {
                ConstructionSystem::orderWorkerToBuild(
                    world, production, movement, *builder, data.typeId, vein->getPosition());
            }
            return;
        }
        // A rift gate stands where the army gathers, everything else at home.
        const auto enemyHall = data.descent.any() ? targetHall(world) : nullptr;
        const auto center = enemyHall ? rallyPoint(world) : hall->getPosition();
        const auto front = enemyHall ? enemyHall->getPosition() : rallyPoint(world);
        if (const auto site = ConstructionSystem::findBuildSiteNear(world, center, front, data, *builder)) {
            ConstructionSystem::orderWorkerToBuild(world, production, movement, *builder, data.typeId, *site);
        }
    }

    void AiController::resumeSites(world::GameWorld& world, MovementSystem& movement) const {
        std::vector<std::shared_ptr<model::Building>> sites;
        std::unordered_set<ecs::EntityId> attended;  // only looked up, so its order does not matter
        for (const auto& element : world.getElements()) {
            if (const auto building = std::dynamic_pointer_cast<model::Building>(element);
                building && building->getTeamId() == m_playerId && !building->isComplete() &&
                building->getAction() != model::ActionType::Dead) {
                sites.push_back(building);
            } else if (const auto unit = std::dynamic_pointer_cast<model::Unit>(element);
                       unit && unit->getTeamId() == m_playerId &&
                       unit->getAction() == model::ActionType::Build) {
                attended.insert(unit->buildSiteId());
            }
        }
        for (const auto& site : sites) {
            if (attended.contains(site->entityId())) continue;
            const auto builder = findBuilder(world, m_playerId);
            if (!builder) return;
            builder->clearOrderQueue();
            movement.cancelQueuedPath(*builder);
            builder->buildAt(site.get());
        }
    }

    void AiController::emitStateFeedback(world::GameWorld& world) {
        if (m_state == m_lastFeedbackState) {
            return;
        }
        m_lastFeedbackState = m_state;
        if (m_state == BuildOrderState::Attack) {
            world::emitSound(world, world::SoundCue::AttackOrder, rallyPoint(world), 35.0f);
        }
    }

    void AiController::update(
        world::GameWorld& world, MovementSystem& movement, ProductionSystem& production,
        const EconomySystem& economy, const float dt, const bool passive) {
        if (world.gameResult() != world::GameResult::InProgress) {
            return;
        }
        if (const auto* slot = world.player(m_playerId); slot && slot->eliminated) {
            return;
        }

        updateBuildOrder(world);
        updateProduction(world, movement, production, dt);
        updateWorkers(world, movement, economy, dt);
        // Passive mode (MatchConfig debug switch) skips the offensive passes so
        // the enemy never sorties or waves against the player.
        if (!passive) {
            updateDefense(world, movement, dt);
            updateWaves(world, movement, dt);
        }
    }

    void AiController::updateBuildOrder(world::GameWorld& world) {
        const auto barracks = queries::findArmyProducer(world, m_playerId);
        const int army = armyValue(world, m_playerId, false);
        if (!barracks) {
            m_state = army > 0 ? BuildOrderState::Rebuild : BuildOrderState::BuildBarracks;
        } else if (army >= kAiWaveArmyValue) {
            m_state = BuildOrderState::Attack;
        } else if (army > 0 ||
                   queries::findArmyProducer(world, m_playerId, true)) {
            m_state = BuildOrderState::ProduceArmy;
        } else {
            m_state = BuildOrderState::Gather;
        }
        emitStateFeedback(world);
    }

    void AiController::updateProduction(
        world::GameWorld& world, MovementSystem& movement, ProductionSystem& production, const float dt) {
        m_produceTimer += dt;
        if (m_produceTimer < kAiProduceInterval) {
            return;
        }
        m_produceTimer = 0.f;

        resumeSites(world, movement);
        model::Cost reserved {};
        if (const auto* next = nextBuilding(world)) {
            if (world.playerResources(m_playerId).canAfford(next->cost())) {
                startBuilding(world, movement, production, *next);
            } else {
                // Only what it still has to save for is set aside. A building that has no
                // place or no worker must not keep the soldiers waiting.
                reserved = next->cost();
            }
        }
        trainUnits(world, reserved);
        fuseSpirits(world, reserved);
        research(world, reserved);
        mendUnits(world);
    }

    void AiController::mendUnits(world::GameWorld& world) const {
        const auto& registry = data::DataRegistry::global();
        for (const auto& element : world.getElements()) {
            const auto building = std::dynamic_pointer_cast<model::Building>(element);
            if (!building || building->getTeamId() != m_playerId || !building->isComplete() ||
                building->getAction() == model::ActionType::Dead) {
                continue;
            }
            const auto& data = registry.buildingOrDefault(building->typeId());
            if (data.autoRepairRadius > 0.0f) building->setAutoRepair(true);
            // It takes the place of one in training, so one at a time.
            if (data.restores.kinds.empty() || !queries::conversionsAt(world, *building).empty() ||
                world.playerResources(m_playerId).gold < kAiShort) {
                continue;
            }
            for (const auto& other : world.getElements()) {
                const auto unit = std::dynamic_pointer_cast<model::Unit>(other);
                if (unit && unit->isWaitingForOrders() && unit->getHp() < unit->getMaxHp() * kAiMendBelow &&
                    ConversionSystem::restore(*unit, *building)) {
                    break;
                }
            }
        }
    }

    void AiController::fuseSpirits(world::GameWorld& world, const model::Cost& reserved) const {
        const auto& registry = data::DataRegistry::global();
        if (registry.fusions().empty()) return;
        std::vector<std::shared_ptr<model::Unit>> idle;
        std::map<type::TypeId, int> have;  // to look up only
        for (const auto& element : world.getElements()) {
            auto unit = std::dynamic_pointer_cast<model::Unit>(element);
            if (!unit || unit->getTeamId() != m_playerId || unit->getAction() == model::ActionType::Dead) continue;
            // Two that are on their way to become one count once, as what they become.
            const auto& change = unit->reshaping();
            if (!change || !change->target.valid()) ++have[unit->typeId()];
            else if (unit->entityId().index < change->partner.index) ++have[change->target];
            if (unit->isWaitingForOrders() && unit->canReshape()) idle.push_back(std::move(unit));
        }
        const auto tech = queries::buildTechState(world, m_playerId);
        while (true) {
            FusionSystem::UnitPair best;
            const data::UnitStaticData* bestKind = nullptr;
            for (std::size_t i = 0; i < idle.size(); ++i) {
                for (std::size_t j = i + 1; j < idle.size(); ++j) {
                    const auto* kind = registry.fusionOf(idle[i]->typeId(), idle[j]->typeId());
                    if (!kind || (bestKind && have[kind->typeId] >= have[bestKind->typeId]) ||
                        !tech::TechTreeValidator::canProduce(tech, kind->typeId).ok ||
                        !leaves(world.playerResources(m_playerId), { kind->goldCost, kind->manaCost, 0 }, reserved) ||
                        !FusionSystem::canFuse(world, *idle[i], *idle[j])) {
                        continue;
                    }
                    best = { idle[i], idle[j] };
                    bestKind = kind;
                }
            }
            if (!bestKind) return;
            FusionSystem::begin(world, *best.first, *best.second, bestKind->typeId);
            ++have[bestKind->typeId];
            std::erase(idle, best.first);
            std::erase(idle, best.second);
        }
    }

    void AiController::trainUnits(world::GameWorld& world, const model::Cost& reserved) const {
        const auto& registry = data::DataRegistry::global();
        int workerCount = 0;
        model::Cost nextWorker {};
        std::map<type::TypeId, int> have;  // soldiers of each kind it can train, those in training too
        const auto tech = queries::buildTechState(world, m_playerId);
        const auto hitsAir = [&registry](const type::TypeId unit) {
            return registry.unitOrDefault(unit).countsAsArmy && registry.unitOrDefault(unit).attacksAir;
        };
        int antiAirValue = 0;
        int machines = 0;
        std::vector<std::shared_ptr<model::Building>> ready;
        for (const auto& element : world.getElements()) {
            const auto building = std::dynamic_pointer_cast<model::Building>(element);
            if (!building || building->getTeamId() != m_playerId || !building->isComplete() ||
                building->getAction() == model::ActionType::Dead) {
                continue;
            }
            for (const auto unit : registry.buildingOrDefault(building->typeId()).produces) {
                if (tech::TechTreeValidator::canProduce(tech, unit).ok) {
                    have.try_emplace(unit, 0);
                }
                if (registry.unitOrDefault(unit).canGather) nextWorker = registry.unitOrDefault(unit).cost();
            }
            for (int i = 0; i < building->trainQueueSize(); ++i) {
                const auto queued = building->trainQueueAt(i);
                if (registry.researchStep(queued)) continue;
                if (const auto kind = have.find(queued); kind != have.end()) {
                    kind->second += registry.unitOrDefault(queued).unitsPerOrder;
                }
                workerCount += registry.unitOrDefault(queued).canGather ? 1 : 0;
                antiAirValue += hitsAir(queued) ? valueOf(queued) * registry.unitOrDefault(queued).unitsPerOrder : 0;
            }
            // The next one is ordered before the building stands empty until the next look at it.
            // Peoples with quick, cheap soldiers would lose the most by that.
            const auto trainees = queries::conversionsAt(world, *building).size();
            if (trainees > static_cast<std::size_t>(registry.buildingOrDefault(building->typeId()).trainSlots)) {
                continue;
            }
            if (building->trainQueueSize() == 0 ||
                (building->trainQueueSize() == 1 && building->trainTimeLeft() <= kAiProduceInterval)) {
                ready.push_back(building);
            }
        }
        int enemyAirValue = 0;
        for (const auto& element : world.getElements()) {
            const auto unit = std::dynamic_pointer_cast<model::Unit>(element);
            if (!unit || unit->getAction() == model::ActionType::Dead) {
                continue;
            }
            if (unit->getTeamId() != m_playerId) {
                const bool threat = unit->isFlying() && world.areEnemies(m_playerId, unit->getTeamId());
                enemyAirValue += threat ? valueOf(unit->typeId()) : 0;
                continue;
            }
            // One that was called for a moment is no reason to train fewer.
            workerCount += unit->canGather() && !unit->has(data::UnitTag::Summoned) ? 1 : 0;
            const auto kind = kindOf(*unit);
            machines += unit->has(data::UnitTag::Machine) ? 1 : 0;
            antiAirValue += hitsAir(kind) ? valueOf(kind) : 0;
            const auto count = [&have](const type::TypeId one) {
                if (const auto known = have.find(one); known != have.end()) ++known->second;
            };
            count(kind);
            // Two that became one still are the soldiers it ordered.
            for (const auto part : registry.unitOrDefault(kind).fusedFrom) count(part);
            // So is a machine with other equipment, or bare ones would be the rarest for ever.
            if (registry.unitOrDefault(kind).isRefit) count(registry.unitOrDefault(kind).convertsFrom);
        }
        forEachPact(world, m_playerId, [&](const type::TypeId kind) {
            if (const auto known = have.find(kind); known != have.end()) ++known->second;
            antiAirValue += hitsAir(kind) ? valueOf(kind) : 0;
        });
        const int wanted = wantedWorkers(world, m_playerId);
        // While the enemy has more in the air than it could answer, those who can come first.
        const bool needsAntiAir = enemyAirValue > antiAirValue;

        auto resources = world.playerResources(m_playerId);
        const bool spareMana = resources.mana >= kAiSpareMana && resources.mana * 2 > resources.gold * 3;
        const auto manaPercent = [&registry](const type::TypeId unit) {
            const auto cost = registry.fullCost(registry.unitOrDefault(unit));
            return cost.mana * 100 / std::max(1, cost.gold + cost.mana);
        };

        // The kind there is least of, in the order the race lists its buildings. A map of
        // TypeId goes by index, which depends on the order the data was read in.
        const auto rarestOf = [&](const std::vector<type::TypeId>& units) {
            int mostMana = 0;
            for (const auto unit : units) {
                if (have.contains(unit) && registry.unitOrDefault(unit).countsAsArmy) {
                    mostMana = std::max(mostMana, manaPercent(unit));
                }
            }
            // What reaches nothing but flyers waits until there are some.
            const auto hasUse = [&](const type::TypeId unit) {
                const auto& data = registry.unitOrDefault(unit);
                // One to repair for every few machines, and none before there are any.
                if (data.repair.any()) return (have.at(unit) + 1) * kAiSoldiersPerHelper <= machines;
                return data.attacksGround || !data.attacksAir || needsAntiAir;
            };
            const auto rank = [&](const type::TypeId unit) {
                // With mana to spare there may be more of the kind that takes the most of it.
                const int lead = spareMana && manaPercent(unit) == mostMana ? kAiMixSlack : 0;
                // Those without a weapon need others to help: one of them for every few soldiers of a kind.
                const int weight = registry.unitOrDefault(unit).isUnarmed() ? kAiSoldiersPerHelper : 1;
                return std::pair { needsAntiAir && !hitsAir(unit), have.at(unit) * weight - lead };
            };
            type::TypeId rarest {};
            for (const auto unit : units) {
                if (have.contains(unit) && registry.unitOrDefault(unit).countsAsArmy && hasUse(unit) &&
                    (!rarest.valid() || rank(unit) < rank(rarest))) {
                    rarest = unit;
                }
            }
            return rarest;
        };
        std::vector<type::TypeId> soldiers;  // each once: what a building only begins is not in it
        for (const auto id : queries::raceOf(world, m_playerId).buildings) {
            const auto& produces = registry.buildingOrDefault(id).produces;
            soldiers.insert(soldiers.end(), produces.begin(), produces.end());
        }

        for (const auto& building : ready) {
            // 병력을 생산하지 않는 건물은 경제 건물이다 — 일꾼 상한을 적용하고
            // 집결점을 주지 않는다. "타운홀인가"가 아니라 "무엇을 생산하는가"로 가른다.
            const auto& buildingData = registry.buildingOrDefault(building->typeId());
            // A hall that can train soldiers does so once there are enough workers.
            const bool army = building->producesArmy() ||
                (workerCount >= wanted && std::ranges::any_of(buildingData.produces, [&registry](const auto kind) {
                    return registry.unitOrDefault(kind).countsAsArmy;
                }));
            // A kind made of another needs one of those that stands about, or else the building that
            // trains those makes the whole of it.
            auto offers = buildingData.produces;
            std::erase_if(offers, [&](const type::TypeId kind) {
                const auto& data = registry.unitOrDefault(kind);
                const auto base = data.convertsFrom;
                const auto recruit = base.valid() ? queries::findConvertible(world, *building, data) : nullptr;
                // It keeps the equipment a machine has got already.
                return base.valid() && !(recruit && recruit->typeId() == base && recruit->isWaitingForOrders());
            });
            offers.insert(offers.end(), buildingData.sendsOnTo.begin(), buildingData.sendsOnTo.end());
            std::erase_if(offers, [&](const type::TypeId kind) {
                const auto base = have.find(registry.unitOrDefault(kind).convertsFrom);
                // A machine is worth little before it has its equipment.
                return base != have.end() && !registry.unitOrDefault(kind).isRefit && base->second < kAiBaseSoldiers;
            });
            // A cart pays off once there are fights. It takes one turn of the building now and then.
            const auto cart = std::ranges::find_if(offers, [&](const type::TypeId kind) {
                return registry.unitOrDefault(kind).hauls > 0 && have.contains(kind);
            });
            const bool wantsCart = cart != offers.end() && have.at(*cart) < kAiCarts &&
                armyValue(world, m_playerId, false) >= kAiArmyValuePerCart * (have.at(*cart) + 1);
            const auto unit = wantsCart ? *cart
                            : army ? rarestOf(offers) : ProductionSystem::defaultUnitFor(building->typeId());
            const auto* unitData = registry.unit(unit);
            if (!unitData) continue;  // the building trains nothing, or nothing right now

            const auto cost = queries::trainCost(*building, *unitData);
            if (army) {
                if (building->producesArmy()) building->setRally({ .point = rallyPoint(world) });
                auto kept = reserved;
                // The hall trains one worker at a time. Without this the barracks would have
                // spent the gold for the next one before it is done.
                if (workerCount < wanted) {
                    kept.gold += nextWorker.gold;
                    kept.mana += nextWorker.mana;
                }
                // Cheap soldiers would eat up all the gold before the dear ones ever get
                // their turn. So a kind that is well ahead leaves enough for the rarest one, and
                // so does one that is no help against the flyers over there.
                const auto rarest = rarestOf(soldiers);
                // A kind it has none of comes before the second one of any other. Else a dear one never came
                // when the mana came in slowly.
                const int slack = !spareMana && rarest.valid() && have.at(rarest) == 0 ? 0 : kAiMixSlack;
                const bool ahead = rarest.valid() && have.at(unit) > have.at(rarest) + slack;
                const bool noHelp = rarest.valid() && needsAntiAir && !hitsAir(unit) && hitsAir(rarest);
                if (ahead || noHelp) {
                    const auto next = registry.fullCost(registry.unitOrDefault(rarest));
                    kept.gold += next.gold;
                    kept.mana += next.mana;
                }
                if (!leaves(resources, cost, kept)) continue;
            } else if (!wantsCart && workerCount >= wanted) {
                continue;
            }
            if (!queries::trainRefusal(world, *building, unit).refused()) {
                ProductionSystem::start(world, *building, unit);
                resources = world.playerResources(m_playerId);
                have[unit] += unitData->unitsPerOrder;
                workerCount += unitData->canGather ? 1 : 0;
            }
        }
    }

    void AiController::repairBuildings(world::GameWorld& world, MovementSystem& movement) const {
        const auto& registry = data::DataRegistry::global();
        const auto& rule = queries::raceOf(world, m_playerId).buildingRepair;
        // Those that heal by themselves need nobody.
        if (rule.isByItself()) return;
        std::shared_ptr<model::Building> worst;  // the hall before all others
        int gatherers = 0, repairers = 0;
        for (const auto& element : world.getElements()) {
            if (const auto unit = std::dynamic_pointer_cast<model::Unit>(element);
                unit && unit->getTeamId() == m_playerId) {
                gatherers += unit->getAction() == model::ActionType::Gather && !unit->has(data::UnitTag::Summoned) ? 1 : 0;
                const auto site = std::dynamic_pointer_cast<model::Building>(world.resolve(unit->buildTargetId()));
                repairers += unit->getAction() == model::ActionType::Build && site && site->isComplete() ? 1 : 0;
                continue;
            }
            const auto building = std::dynamic_pointer_cast<model::Building>(element);
            if (!building || building->getTeamId() != m_playerId || !building->isComplete() ||
                building->getAction() == model::ActionType::Dead || hpShare(*building) >= kAiRepairBelow) {
                continue;
            }
            const auto rank = [&](const model::Building& one) {
                return std::pair { !registry.buildingOrDefault(one.typeId()).isMainBuilding, hpShare(one) };
            };
            if (!worst || rank(*building) < rank(*worst)) worst = building;
        }
        if (!worst) return;

        if (rule.isByButton()) {
            const auto have = world.playerResources(m_playerId);
            const bool hall = registry.buildingOrDefault(worst->typeId()).isMainBuilding;
            // The hall is worth the last remains and the last mana. Others leave some for the army.
            const int stock = rule.kind == data::BuildingRepairKind::Mana ? have.mana : have.remains;
            const int spare = hall ? 0 : rule.kind == data::BuildingRepairKind::Mana ? kAiShort : 1;
            // Nothing of what it gives may go to waste.
            const bool worthIt = BuildingMendSystem::mendGain(*worst) == sim::percentOf(sim::Fixed::fromFloat(worst->getMaxHp()), rule.percent);
            if (worthIt && stock >= rule.cost + spare) BuildingMendSystem::mend(world, *worst);
            return;
        }
        // Workers beside an armed enemy would only be killed.
        if (isArmedEnemyNear(world, m_playerId, worst->getPosition()) ||
            world.playerResources(m_playerId).gold < kAiShort) {
            return;
        }
        for (; repairers < rule.maxHelpers && gatherers > kAiMinGatherers; ++repairers, --gatherers) {
            const auto worker = findBuilder(world, m_playerId);
            if (!worker) return;
            worker->clearOrderQueue();
            if (ConstructionSystem::orderWorkerTo(world, movement, *worker, *worst).refused()) return;
        }
    }

    void AiController::callLaborers(world::GameWorld& world, const EconomySystem& economy) const {
        const auto& registry = data::DataRegistry::global();
        if (world.playerResources(m_playerId).remains < kAiRemainsForLaborer) return;
        std::shared_ptr<model::Unit> caller;
        for (const auto& element : world.getElements()) {
            const auto unit = std::dynamic_pointer_cast<model::Unit>(element);
            if (unit && unit->getTeamId() == m_playerId && !caller && unit->getAction() == model::ActionType::Gather &&
                registry.unitOrDefault(unit->typeId()).gathering.laborer.valid()) {
                caller = unit;
            }
            // Repairs and soldiers come first while somebody is at the gates.
            const auto building = std::dynamic_pointer_cast<model::Building>(element);
            if (building && building->getTeamId() == m_playerId && isArmedEnemyNear(world, m_playerId, building->getPosition())) {
                return;
            }
        }
        if (caller) RemainsSystem::callLaborer(world, *caller, economy);
    }

    void AiController::updateWorkers(world::GameWorld& world, MovementSystem& movement, const EconomySystem& economy,
                                     const float dt) {
        m_gatherTimer += dt;
        if (m_gatherTimer < kAiGatherInterval) {
            return;
        }
        m_gatherTimer = 0.f;
        repairBuildings(world, movement);
        callLaborers(world, economy);

        int gathering = 0;
        int onMana = 0;
        for (const auto& element : world.getElements()) {
            const auto worker = std::dynamic_pointer_cast<model::Unit>(element);
            if (worker && worker->getTeamId() == m_playerId &&
                worker->getAction() == model::ActionType::Gather) {
                ++gathering;
                onMana += worker->targetGatherType() == model::ResourceNode::ResourceType::Mana ? 1 : 0;
            }
        }

        using enum model::ResourceNode::ResourceType;
        // At most half of them on mana, and never fewer than the usual share.
        const auto resources = world.playerResources(m_playerId);
        const bool enoughMana = resources.mana >= kAiPlenty && resources.mana > resources.gold;
        std::optional<model::ResourceNode::ResourceType> scarce;
        if (resources.gold >= kAiPlenty && resources.mana < kAiShort && (onMana + 1) * 2 <= gathering) {
            scarce = Mana;
        } else if (resources.mana >= kAiPlenty && resources.gold < kAiShort && onMana > 1) {
            scarce = Gold;
        } else if (!enoughMana && (onMana + 1) * kAiManaShare <= gathering) {
            scarce = Mana;  // the first mine stands only when the workers are all at the gold
        }

        for (const auto& element : world.getElements()) {
            auto worker = std::dynamic_pointer_cast<model::Unit>(element);
            if (!worker || worker->getTeamId() != m_playerId || !worker->canGather()) {
                continue;
            }
            // One that carries something brings it home first.
            const bool changesOver = scarce && worker->getAction() == model::ActionType::Gather &&
                                     worker->targetGatherType() != *scarce && !worker->isReturningCargo();
            if (worker->getAction() != model::ActionType::Idle && !changesOver) {
                continue;
            }

            const auto dropOff = queries::findClosestDropOffFor(world, *worker);
            if (!dropOff) {
                continue;
            }

            const auto home = dropOff->getPosition();
            const bool toMana = changesOver ? *scarce == Mana : !enoughMana && (onMana + 1) * kAiManaShare <= gathering + 1;
            auto resource = queries::findClosestAvailableResource(world, toMana ? Mana : Gold, *worker);
            if (!changesOver && (!resource || !EconomySystem::isNearby(*resource, home))) {
                // Taking turns at the gold at home beats the way to the next base, where they would
                // also be killed.
                if (economy.gatherNear(world, *worker, Gold, home)) {
                    ++gathering;
                    continue;
                }
                if (!resource) {
                    resource = queries::findClosestAvailableResource(world, toMana ? Gold : Mana, *worker);
                }
            }
            if (!resource || !economy.gatherAt(world, *worker, *resource)) {
                continue;
            }
            if (changesOver) {
                onMana += toMana ? 1 : -1;
                scarce.reset();  // one at a time
            } else {
                ++gathering;
                onMana += worker->targetGatherType() == Mana ? 1 : 0;
            }
        }
    }

    void AiController::updateDefense(world::GameWorld& world, MovementSystem& movement, const float dt) {
        m_defenseTimer += dt;
        if (m_defenseTimer < kAiDefenseInterval) {
            return;
        }
        m_defenseTimer = 0.0f;

        // The first soldier near a building in each layer.
        std::shared_ptr<model::Unit> walker;
        std::shared_ptr<model::Unit> flyer;
        for (const auto& element : world.getElements()) {
            auto building = std::dynamic_pointer_cast<model::Building>(element);
            if (!building ||
                building->getTeamId() != m_playerId ||
                building->getAction() == model::ActionType::Dead) {
                continue;
            }
            for (const auto& nearby : world::queryRadius(
                     world, building->getPosition(), kAiDefenseRadius)) {
                auto unit = std::dynamic_pointer_cast<model::Unit>(nearby);
                if (unit &&
                    world.areEnemies(m_playerId, unit->getTeamId()) &&
                    unit->countsAsArmy() &&
                    unit->getAction() != model::ActionType::Dead) {
                    auto& threat = unit->isFlying() ? flyer : walker;
                    if (!threat) threat = std::move(unit);
                }
            }
            if (walker && flyer) break;
        }

        openRifts(world, walker || flyer);
        minorTactics(world, movement);
        if (!walker && !flyer) {
            return;
        }

        for (const auto& element : world.getElements()) {
            auto unit = std::dynamic_pointer_cast<model::Unit>(element);
            if (unit &&
                unit->getTeamId() == m_playerId &&
                unit->countsAsArmy() &&
                unit->isWaitingForOrders()) {
                // Swords would only crowd together below a flyer.
                const auto* threat = unit->canAttackTarget(walker.get()) ? walker.get()
                                   : unit->canAttackTarget(flyer.get()) ? flyer.get()
                                   : nullptr;
                if (threat) movement.issueAttackMove(world, *unit, threat->getPosition());
            }
        }
        world::emitSound(world, world::SoundCue::AttackOrder, (walker ? walker : flyer)->getPosition(), 34.0f);
    }

    void AiController::minorTactics(world::GameWorld& world, MovementSystem& movement) const {
        const auto& registry = data::DataRegistry::global();
        const auto rally = rallyPoint(world);
        const auto withdraw = [&](model::Unit& unit) {
            if ((walk::toFixed(unit.getPosition()) - walk::toFixed(rally)).length() > sim::Fixed::fromFloat(kAiRallyRadius)) {
                movement.issueMove(world, unit, rally);
            }
        };
        for (const auto& element : world.getElements()) {
            const auto unit = std::dynamic_pointer_cast<model::Unit>(element);
            if (!unit || unit->getTeamId() != m_playerId || !unit->countsAsArmy()) continue;
            const auto* target = unit->attackTarget();
            if (!target || unit->getAction() == model::ActionType::Dead) continue;
            const auto& data = registry.unitOrDefault(unit->typeId());
            const auto part = hpShare(*unit);
            if (data.recovery.any() && part < kAiWithdrawBelow) {
                withdraw(*unit);
                continue;
            }
            // One that drinks gets nothing from walls and workers. Hurt, it turns to a soldier, unless there
            // are too many of them: then it is better off elsewhere.
            const auto* victim = dynamic_cast<const model::Unit*>(target);
            if (!data.drain.any() || part >= kAiThirstyBelow || (victim && victim->isFighter())) continue;
            std::shared_ptr<model::Unit> weakest;
            int friends = 0, enemies = 0;
            for (const auto& other : world::queryRadius(world, unit->getPosition(), data.acquisitionRange)) {
                const auto near = std::dynamic_pointer_cast<model::Unit>(other);
                if (!near || near->getAction() == model::ActionType::Dead || !near->isFighter()) continue;
                if (near->getTeamId() == m_playerId) {
                    friends += valueOf(near->typeId());
                } else if (world.areEnemies(m_playerId, near->getTeamId())) {
                    enemies += valueOf(near->typeId());
                    const auto cell = world.gridTransform().worldToGrid(near->getPosition());
                    const bool visible = world.fog(m_playerId).get(cell.x, cell.y) == map::FogOfWar::State::Visible;
                    if (visible && unit->canAttackTarget(near.get()) && (!weakest || near->getHp() < weakest->getHp())) weakest = near;
                }
            }
            if (!weakest) continue;
            if (enemies > friends * 2) withdraw(*unit);
            else unit->attack(weakest.get());
        }
    }

    void AiController::openRifts(world::GameWorld& world, const bool threatened) const {
        const auto& registry = data::DataRegistry::global();
        if (!registry.usesPacts(queries::raceOf(world, m_playerId))) return;
        std::shared_ptr<model::Building> gate;
        for (const auto& element : world.getElements()) {
            auto building = std::dynamic_pointer_cast<model::Building>(element);
            if (building && building->getTeamId() == m_playerId && building->isComplete() &&
                building->getAction() != model::ActionType::Dead &&
                registry.buildingOrDefault(building->typeId()).descent.any()) {
                gate = std::move(building);
                break;
            }
        }
        auto& pacts = world.pacts(m_playerId);
        pacts.held = false;
        // While the gate rests, the throne calls them in.
        if (!gate || pacts.gateRest > 0 || !pacts.coming.empty()) return;

        const auto at = walk::toFixed(gate->getPosition());
        std::optional<sim::FixedVec2> enemy;
        for (const auto& near : world::queryRadius(world, gate->getPosition(), kAiDefenseRadius)) {
            const auto unit = std::dynamic_pointer_cast<model::Unit>(near);
            if (unit && unit->countsAsArmy() && unit->getAction() != model::ActionType::Dead &&
                world.areEnemies(m_playerId, unit->getTeamId())) {
                const auto spot = walk::toFixed(unit->getPosition());
                if (!enemy || (spot - at).length() < (*enemy - at).length()) enemy = spot;
            }
        }
        if (threatened && !enemy) return;  // they are needed at home

        int food = 0;
        for (const auto kind : pacts.waiting) food += registry.unitOrDefault(kind).foodCost;
        if (food < (enemy ? 1 : kAiDescentFood)) {
            pacts.held = true;
            return;
        }
        // Towards the enemy, and otherwise wherever there is room beside the gate.
        const auto hall = targetHall(world);
        const auto toward = enemy ? *enemy : hall ? walk::toFixed(hall->getPosition()) : at;
        constexpr sim::Fixed kNone {};
        // Without anywhere to go the first one is the gate itself, which is refused like any wall.
        for (const auto& place : { sim::stepToward(at, toward, kAiDescentDistance),
                                   at + sim::FixedVec2 { kNone, kAiDescentDistance },
                                   at + sim::FixedVec2 { kAiDescentDistance, kNone },
                                   at - sim::FixedVec2 { kNone, kAiDescentDistance },
                                   at - sim::FixedVec2 { kAiDescentDistance, kNone } }) {
            const auto spot = walk::toWorld(place);
            if (RiftSystem::descendRefusal(world, *gate, spot).refused()) continue;
            RiftSystem::open(world, *gate, spot);
            return;
        }
    }

    void AiController::updateWaves(world::GameWorld& world, MovementSystem& movement, const float dt) {
        m_waveTimer += dt;

        const int idleArmy = armyValue(world, m_playerId, true);

        // Attack once a real force has massed, or after the timeout so a stalled
        // economy still eventually pressures the player.
        const bool massReady = idleArmy >= kAiWaveArmyValue;
        const bool timedOut = m_waveTimer >= kAiWaveInterval;
        if ((!massReady && !timedOut) || idleArmy == 0) {
            if (idleArmy > 0) {
                const auto rally = rallyPoint(world);
                for (const auto& element : world.getElements()) {
                    auto unit = std::dynamic_pointer_cast<model::Unit>(element);
                    if (unit &&
                        unit->getTeamId() == m_playerId &&
                        unit->countsAsArmy() &&
                        unit->isWaitingForOrders() &&
                        queries::distanceSq(unit->getPosition(), rally) >
                            kAiRallyRadius * kAiRallyRadius) {
                        movement.issueRally(world, *unit, rally, false);
                    }
                }
            }
            return;
        }
        m_waveTimer = 0.f;

        const auto target = targetHall(world);
        if (!target) {
            return;
        }
        for (const auto& element : world.getElements()) {
            auto unit = std::dynamic_pointer_cast<model::Unit>(element);
            if (unit &&
                unit->getTeamId() == m_playerId &&
                unit->countsAsArmy() &&
                unit->isWaitingForOrders() && !isResting(*unit)) {
                movement.issueAttackMove(world, *unit, target->getPosition());
            }
        }
        world::emitSound(world, world::SoundCue::AttackOrder, target->getPosition(), 42.0f);
    }
}

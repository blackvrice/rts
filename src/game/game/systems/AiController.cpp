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
#include "core/model/Building.hpp"
#include "core/model/ResourceNode.hpp"
#include "core/model/Unit.hpp"
#include "core/world/GameWorld.hpp"
#include "core/world/WorldRuntimeServices.hpp"
#include "game/game/systems/ConstructionSystem.hpp"
#include "game/game/systems/GameplayQueries.hpp"
#include "game/game/systems/MovementSystem.hpp"
#include "game/game/systems/ProductionSystem.hpp"

namespace rts::core::manager {
    namespace {
        constexpr float kAiProduceInterval = 5.0f;   // build and train cadence
        constexpr float kAiGatherInterval = 3.0f;     // assign idle workers cadence
        constexpr float kAiDefenseInterval = 1.0f;    // tactical threat scan cadence
        constexpr float kAiWaveInterval = 45.0f;       // send a wave even if undersized
        constexpr int   kAiMaxWorkers = 6;             // economy worker cap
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

        // Whether paying `cost` leaves what is set aside. A resource the cost does not
        // touch is no reason to wait: soldiers that need no mana come when the mana is gone.
        bool leaves(const model::PlayerResourceState& have, const model::Cost& cost,
                    const model::Cost& reserved) {
            return (cost.gold == 0 || have.gold - cost.gold >= reserved.gold) &&
                   (cost.mana == 0 || have.mana - cost.mana >= reserved.mana);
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
        const auto& registry = data::DataRegistry::global();
        int value = 0;
        for (const auto& element : world.getElements()) {
            auto unit = std::dynamic_pointer_cast<model::Unit>(element);
            if (unit &&
                unit->getTeamId() == teamId &&
                unit->countsAsArmy() &&
                unit->getAction() != model::ActionType::Dead &&
                (!idleOnly || unit->isWaitingForOrders())) {
                const auto cost = registry.unitOrDefault(unit->typeId()).cost();
                value += cost.gold + cost.mana;
            }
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
        for (const auto& element : world.getElements()) {
            const auto building = std::dynamic_pointer_cast<model::Building>(element);
            if (!building || building->getTeamId() != m_playerId ||
                building->getAction() == model::ActionType::Dead) {
                continue;
            }
            owned.insert(building->typeId());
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

        const auto* next = firstOf(unownedArmyBuilding);
        if (!next) {
            return nullptr;
        }
        // Soldiers first, or an early attack finds nobody at home. With money to spare it
        // does not wait for them.
        const auto cost = next->cost();
        const bool rich = resources.gold >= cost.gold * 2 && resources.mana >= cost.mana * 2;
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
            const auto near = world::queryRadius(world, at, kAiDefenseRadius);
            const bool guarded = std::ranges::any_of(near, [&](const auto& other) {
                const auto unit = std::dynamic_pointer_cast<model::Unit>(other);
                return unit && unit->countsAsArmy() && unit->getAction() != model::ActionType::Dead &&
                       world.areEnemies(m_playerId, unit->getTeamId());
            });
            if (guarded) continue;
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
        if (const auto site = ConstructionSystem::findBuildSiteNear(
                world, hall->getPosition(), rallyPoint(world), data, *builder)) {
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
        const float dt, const bool passive) {
        if (world.gameResult() != world::GameResult::InProgress) {
            return;
        }
        if (const auto* slot = world.player(m_playerId); slot && slot->eliminated) {
            return;
        }

        updateBuildOrder(world);
        updateProduction(world, movement, production, dt);
        updateWorkers(world, dt);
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
    }

    void AiController::trainUnits(world::GameWorld& world, const model::Cost& reserved) const {
        const auto& registry = data::DataRegistry::global();
        int workerCount = 0;
        model::Cost nextWorker {};
        std::map<type::TypeId, int> have;  // soldiers of each kind it can train, those in training too
        const auto valueOf = [&registry](const type::TypeId unit) {
            const auto cost = registry.unitOrDefault(unit).cost();
            return cost.gold + cost.mana;
        };
        const auto hitsAir = [&registry](const type::TypeId unit) {
            return registry.unitOrDefault(unit).countsAsArmy && registry.unitOrDefault(unit).attacksAir;
        };
        int antiAirValue = 0;
        std::vector<std::shared_ptr<model::Building>> ready;
        for (const auto& element : world.getElements()) {
            const auto building = std::dynamic_pointer_cast<model::Building>(element);
            if (!building || building->getTeamId() != m_playerId || !building->isComplete() ||
                building->getAction() == model::ActionType::Dead) {
                continue;
            }
            for (const auto unit : registry.buildingOrDefault(building->typeId()).produces) {
                have.try_emplace(unit, 0);
                if (registry.unitOrDefault(unit).canGather) nextWorker = registry.unitOrDefault(unit).cost();
            }
            for (int i = 0; i < building->trainQueueSize(); ++i) {
                const auto queued = building->trainQueueAt(i);
                ++have[queued];
                workerCount += registry.unitOrDefault(queued).canGather ? 1 : 0;
                antiAirValue += hitsAir(queued) ? valueOf(queued) : 0;
            }
            // The next one is ordered before the building stands empty until the next look at it.
            // Peoples with quick, cheap soldiers would lose the most by that.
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
            workerCount += unit->canGather() ? 1 : 0;
            antiAirValue += hitsAir(unit->typeId()) ? valueOf(unit->typeId()) : 0;
            if (const auto kind = have.find(unit->typeId()); kind != have.end()) ++kind->second;
        }
        // While the enemy has more in the air than it could answer, those who can come first.
        const bool needsAntiAir = enemyAirValue > antiAirValue;

        auto resources = world.playerResources(m_playerId);
        const bool spareMana = resources.mana >= kAiSpareMana && resources.mana * 2 > resources.gold * 3;
        const auto manaPercent = [&registry](const type::TypeId unit) {
            const auto cost = registry.unitOrDefault(unit).cost();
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
            const auto rank = [&](const type::TypeId unit) {
                // With mana to spare there may be more of the kind that takes the most of it.
                const int lead = spareMana && manaPercent(unit) == mostMana ? kAiMixSlack : 0;
                return std::pair { needsAntiAir && !hitsAir(unit), have.at(unit) - lead };
            };
            type::TypeId rarest {};
            for (const auto unit : units) {
                if (have.contains(unit) && registry.unitOrDefault(unit).countsAsArmy &&
                    (!rarest.valid() || rank(unit) < rank(rarest))) {
                    rarest = unit;
                }
            }
            return rarest;
        };
        std::vector<type::TypeId> soldiers;
        for (const auto id : queries::raceOf(world, m_playerId).buildings) {
            const auto& produces = registry.buildingOrDefault(id).produces;
            soldiers.insert(soldiers.end(), produces.begin(), produces.end());
        }

        for (const auto& building : ready) {
            // 병력을 생산하지 않는 건물은 경제 건물이다 — 일꾼 상한을 적용하고
            // 집결점을 주지 않는다. "타운홀인가"가 아니라 "무엇을 생산하는가"로 가른다.
            const bool army = building->producesArmy();
            const auto unit = army ? rarestOf(registry.buildingOrDefault(building->typeId()).produces)
                                   : ProductionSystem::defaultUnitFor(building->typeId());
            const auto* unitData = registry.unit(unit);
            if (!unitData) continue;  // the building trains nothing

            const auto cost = unitData->cost();
            if (army) {
                building->setRally({ .point = rallyPoint(world) });
                auto kept = reserved;
                // The hall trains one worker at a time. Without this the barracks would have
                // spent the gold for the next one before it is done.
                if (workerCount < kAiMaxWorkers) {
                    kept.gold += nextWorker.gold;
                    kept.mana += nextWorker.mana;
                }
                // Cheap soldiers would eat up all the gold before the dear ones ever get
                // their turn. So a kind that is well ahead leaves enough for the rarest one, and
                // so does one that is no help against the flyers over there.
                const auto rarest = rarestOf(soldiers);
                const bool ahead = rarest.valid() && have.at(unit) > have.at(rarest) + kAiMixSlack;
                const bool noHelp = rarest.valid() && needsAntiAir && !hitsAir(unit) && hitsAir(rarest);
                if (ahead || noHelp) {
                    const auto next = registry.unitOrDefault(rarest).cost();
                    kept.gold += next.gold;
                    kept.mana += next.mana;
                }
                if (!leaves(resources, cost, kept)) continue;
            } else if (workerCount >= kAiMaxWorkers) {
                continue;
            }
            if (resources.canAfford(cost) && building->trainUnit(unit)) {
                resources.pay(cost);
                ++have[unit];
                workerCount += unitData->canGather ? 1 : 0;
            }
        }
        world.setPlayerResources(m_playerId, resources);
    }

    void AiController::updateWorkers(world::GameWorld& world, const float dt) {
        m_gatherTimer += dt;
        if (m_gatherTimer < kAiGatherInterval) {
            return;
        }
        m_gatherTimer = 0.f;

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
        std::optional<model::ResourceNode::ResourceType> scarce;
        if (resources.gold >= kAiPlenty && resources.mana < kAiShort && (onMana + 1) * 2 <= gathering) {
            scarce = Mana;
        } else if (resources.mana >= kAiPlenty && resources.gold < kAiShort && onMana * kAiManaShare > gathering) {
            scarce = Gold;
        } else if ((onMana + 1) * kAiManaShare <= gathering) {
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

            const bool toMana = changesOver ? *scarce == Mana : (onMana + 1) * kAiManaShare <= gathering + 1;
            auto resource = queries::findClosestAvailableResource(world, toMana ? Mana : Gold, *worker);
            if (!resource && !changesOver) {
                resource = queries::findClosestAvailableResource(world, toMana ? Gold : Mana, *worker);
            }
            if (!resource) {
                continue;
            }

            auto dropOff = queries::findClosestDropOffFor(world, *worker);
            if (dropOff) {
                worker->gather(resource.get(), dropOff.get());
                if (changesOver) {
                    onMana += toMana ? 1 : -1;
                    scarce.reset();  // one at a time
                    continue;
                }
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
                unit->isWaitingForOrders()) {
                movement.issueAttackMove(world, *unit, target->getPosition());
            }
        }
        world::emitSound(world, world::SoundCue::AttackOrder, target->getPosition(), 42.0f);
    }
}

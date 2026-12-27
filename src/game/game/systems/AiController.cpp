#include "game/game/systems/AiController.hpp"

#include <optional>
#include <utility>

#include "core/data/BuildingStaticData.hpp"
#include "core/data/UnitStaticData.hpp"
#include "core/model/Building.hpp"
#include "core/model/ResourceNode.hpp"
#include "core/model/Unit.hpp"
#include "core/world/GameWorld.hpp"
#include "core/world/WorldRuntimeServices.hpp"
#include "game/game/systems/ConstructionSystem.hpp"
#include "game/game/systems/EconomySystem.hpp"
#include "game/game/systems/GameplayQueries.hpp"
#include "game/game/systems/MovementSystem.hpp"
#include "game/game/systems/ProductionSystem.hpp"

namespace rts::core::manager {
    namespace {
        using ResourceType = model::ResourceNode::ResourceType;

        constexpr float kAiProduceInterval = 5.0f;   // train workers/warriors cadence
        constexpr float kAiGatherInterval = 3.0f;     // assign idle workers cadence
        constexpr float kAiDefenseInterval = 1.0f;    // tactical threat scan cadence
        constexpr float kAiWaveInterval = 45.0f;       // send a wave even if undersized
        constexpr int   kAiMaxWorkers = 6;             // economy worker cap
        constexpr int   kAiWaveArmySize = 6;           // launch once this many idle soldiers mass
        constexpr float kAiDefenseRadius = 420.0f;
        // Soldiers this close to the rally point count as gathered. Must cover the
        // whole crowd standing around it, or the outer ones are re-sent every tick.
        constexpr float kAiRallyRadius = 256.0f;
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

    std::shared_ptr<model::Unit> AiController::findIdleWorker(
        const world::GameWorld& world, const int teamId) {
        for (const auto& element : world.getElements()) {
            auto unit = std::dynamic_pointer_cast<model::Unit>(element);
            if (unit &&
                unit->getTeamId() == teamId &&
                unit->canGather() &&
                unit->getAction() == model::ActionType::Idle) {
                return unit;
            }
        }
        return nullptr;
    }

    int AiController::countCombatUnits(
        const world::GameWorld& world, const int teamId, const bool idleOnly) {
        int count = 0;
        for (const auto& element : world.getElements()) {
            auto unit = std::dynamic_pointer_cast<model::Unit>(element);
            if (unit &&
                unit->getTeamId() == teamId &&
                unit->countsAsArmy() &&
                unit->getAction() != model::ActionType::Dead &&
                (!idleOnly || unit->getAction() == model::ActionType::Idle)) {
                ++count;
            }
        }
        return count;
    }

    model::Vector2D AiController::rallyPoint(const world::GameWorld& world) const {
        const auto ownHall = queries::findMainBuilding(world, m_playerId);
        const auto targetHall = queries::findFirstEnemyMainBuilding(world, m_playerId);
        if (ownHall && targetHall) {
            const auto a = ownHall->getPosition();
            const auto b = targetHall->getPosition();
            return { a.x * 0.65f + b.x * 0.35f, a.y * 0.65f + b.y * 0.35f };
        }
        return ownHall ? ownHall->getPosition() : model::Vector2D{ 0.0f, 0.0f };
    }

    bool AiController::tryStartBarracks(world::GameWorld& world, ProductionSystem& production) const {
        if (queries::findArmyProducer(world, m_playerId)) {
            return false;
        }
        auto worker = findIdleWorker(world, m_playerId);
        auto townHall = queries::findMainBuilding(world, m_playerId);
        if (!worker || !townHall) {
            return false;
        }

        const auto data = core::data::buildingStaticDataFor(model::BuildingType::Barracks);
        if (!queries::hasBuildingRequirements(world, m_playerId, data)) {
            return false;
        }

        auto resources = world.playerResources(m_playerId);
        if (!resources.canAfford(data.cost())) {
            return false;
        }

        const auto sitePos = ConstructionSystem::findBuildSiteNear(
            world, townHall->getPosition(), data, *worker);
        if (!sitePos) {
            return false;
        }

        auto site = std::make_shared<model::Building>(
            model::BuildingType::Barracks, *sitePos, m_playerId);
        site->beginConstruction(data.buildTimeSeconds, data.maxHp * 0.1f);
        site->setRally({ .point = rallyPoint(world) });
        production.registerBuildingSpawn(*site);
        world.addElement(site);
        resources.pay(data.cost());
        world.setPlayerResources(m_playerId, resources);
        worker->buildAt(site.get());
        world::emitEffect(world, world::EffectType::ConstructionDust, *sitePos, 72.0f, 0.65f);
        return true;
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

        updateBuildOrder(world, production);
        updateProduction(world, dt);
        updateWorkers(world, economy, dt);
        // Passive mode (MatchConfig debug switch) skips the offensive passes so
        // the enemy never sorties or waves against the player.
        if (!passive) {
            updateDefense(world, movement, dt);
            updateWaves(world, movement, dt);
        }
    }

    void AiController::updateBuildOrder(world::GameWorld& world, ProductionSystem& production) {
        const auto barracks = queries::findArmyProducer(world, m_playerId);
        const int combat = countCombatUnits(world, m_playerId, false);
        if (!barracks) {
            m_state = combat > 0 ? BuildOrderState::Rebuild : BuildOrderState::BuildBarracks;
            tryStartBarracks(world, production);
        } else if (combat >= kAiWaveArmySize) {
            m_state = BuildOrderState::Attack;
        } else if (combat > 0 ||
                   queries::findArmyProducer(world, m_playerId, true)) {
            m_state = BuildOrderState::ProduceArmy;
        } else {
            m_state = BuildOrderState::Gather;
        }
        emitStateFeedback(world);
    }

    void AiController::updateProduction(world::GameWorld& world, const float dt) {
        m_produceTimer += dt;
        if (m_produceTimer < kAiProduceInterval) {
            return;
        }
        m_produceTimer = 0.f;

        auto resources = world.playerResources(m_playerId);

        int workerCount = 0;
        for (const auto& element : world.getElements()) {
            auto unit = std::dynamic_pointer_cast<model::Unit>(element);
            if (unit && unit->getTeamId() == m_playerId &&
                unit->canGather() && unit->getAction() != model::ActionType::Dead) {
                ++workerCount;
            }
        }

        // Train from idle production buildings, paying from the enemy pool. Workers
        // grow the economy up to a cap; barracks keep warriors coming for waves.
        for (const auto& element : world.getElements()) {
            auto building = std::dynamic_pointer_cast<model::Building>(element);
            if (!building ||
                building->getTeamId() != m_playerId ||
                !building->isComplete() ||
                building->getAction() == model::ActionType::Dead ||
                building->trainQueueSize() > 0) {
                continue;
            }

            // 병력을 생산하지 않는 건물은 경제 건물이다 — 일꾼 상한을 적용하고
            // 집결점을 주지 않는다. "타운홀인가"가 아니라 "무엇을 생산하는가"로 가른다.
            if (!building->producesArmy()) {
                if (workerCount >= kAiMaxWorkers) continue;
            } else {
                building->setRally({ .point = rallyPoint(world) });
            }
            const auto unitType = ProductionSystem::defaultUnitFor(building->buildingType());

            const auto cost = core::data::unitStaticDataFor(unitType).cost();
            if (resources.canAfford(cost) && building->trainUnit(unitType)) {
                resources.pay(cost);
                if (unitType == ::rts::UnitType::Worker) {
                    ++workerCount;
                }
            }
        }

        world.setPlayerResources(m_playerId, resources);
    }

    void AiController::updateWorkers(world::GameWorld& world, const EconomySystem& economy, const float dt) {
        m_gatherTimer += dt;
        if (m_gatherTimer < kAiGatherInterval) {
            return;
        }
        m_gatherTimer = 0.f;

        for (const auto& element : world.getElements()) {
            auto worker = std::dynamic_pointer_cast<model::Unit>(element);
            if (!worker ||
                worker->getTeamId() != m_playerId ||
                !worker->canGather() ||
                worker->getAction() != model::ActionType::Idle) {
                continue;
            }

            const auto dropOff = queries::findClosestDropOffFor(world, *worker);
            if (!dropOff) {
                continue;
            }

            const auto home = dropOff->getPosition();
            const auto [wanted, other] = world.playerResources(m_playerId).wood < 120
                ? std::pair { ResourceType::Wood, ResourceType::Gold }
                : std::pair { ResourceType::Gold, ResourceType::Wood };
            auto resource = queries::findClosestAvailableResource(world, wanted, *worker);
            if (!resource || !EconomySystem::isNearby(*resource, home)) {
                // One gold mine keeps all workers of the script busy, even when they take turns.
                // That beats the way to the next base, where they would also be killed.
                if (economy.gatherNear(world, *worker, ResourceType::Gold, home)) {
                    continue;
                }
                if (!resource) {
                    resource = queries::findClosestAvailableResource(world, other, *worker);
                }
            }
            if (resource) {
                economy.gatherAt(world, *worker, *resource);
            }
        }
    }

    void AiController::updateDefense(world::GameWorld& world, MovementSystem& movement, const float dt) {
        m_defenseTimer += dt;
        if (m_defenseTimer < kAiDefenseInterval) {
            return;
        }
        m_defenseTimer = 0.0f;

        std::optional<model::Vector2D> threatPos;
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
                    threatPos = unit->getPosition();
                    break;
                }
            }
            if (threatPos) break;
        }

        if (!threatPos) {
            return;
        }

        for (const auto& element : world.getElements()) {
            auto unit = std::dynamic_pointer_cast<model::Unit>(element);
            if (unit &&
                unit->getTeamId() == m_playerId &&
                unit->countsAsArmy() &&
                unit->getAction() == model::ActionType::Idle) {
                movement.issueAttackMove(world, *unit, *threatPos);
            }
        }
        world::emitSound(world, world::SoundCue::AttackOrder, *threatPos, 34.0f);
    }

    void AiController::updateWaves(world::GameWorld& world, MovementSystem& movement, const float dt) {
        m_waveTimer += dt;

        int idleSoldiers = 0;
        for (const auto& element : world.getElements()) {
            auto unit = std::dynamic_pointer_cast<model::Unit>(element);
            if (unit &&
                unit->getTeamId() == m_playerId &&
                unit->countsAsArmy() &&
                unit->getAction() == model::ActionType::Idle) {
                ++idleSoldiers;
            }
        }

        // Attack once a real force has massed, or after the timeout so a stalled
        // economy still eventually pressures the player.
        const bool massReady = idleSoldiers >= kAiWaveArmySize;
        const bool timedOut = m_waveTimer >= kAiWaveInterval;
        if ((!massReady && !timedOut) || idleSoldiers == 0) {
            if (idleSoldiers > 0) {
                const auto rally = rallyPoint(world);
                for (const auto& element : world.getElements()) {
                    auto unit = std::dynamic_pointer_cast<model::Unit>(element);
                    if (unit &&
                        unit->getTeamId() == m_playerId &&
                        unit->countsAsArmy() &&
                        unit->getAction() == model::ActionType::Idle &&
                        queries::distanceSq(unit->getPosition(), rally) >
                            kAiRallyRadius * kAiRallyRadius) {
                        movement.issueRally(world, *unit, rally, false);
                    }
                }
            }
            return;
        }
        m_waveTimer = 0.f;

        auto target = queries::findFirstEnemyMainBuilding(world, m_playerId);
        if (!target) {
            return;
        }
        for (const auto& element : world.getElements()) {
            auto unit = std::dynamic_pointer_cast<model::Unit>(element);
            if (unit &&
                unit->getTeamId() == m_playerId &&
                unit->countsAsArmy() &&
                unit->getAction() == model::ActionType::Idle) {
                movement.issueAttackMove(world, *unit, target->getPosition());
            }
        }
        world::emitSound(world, world::SoundCue::AttackOrder, target->getPosition(), 42.0f);
    }
}

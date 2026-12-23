#include "GameLogicManagerInternal.hpp"

namespace rts::core::manager {
    using namespace glm_detail;

    // =========================================================
    // Enemy AI & Victory / Defeat
    // =========================================================
    namespace {
        constexpr float kAiProduceInterval = 5.0f;   // train workers/warriors cadence
        constexpr float kAiGatherInterval = 3.0f;     // assign idle workers cadence
        constexpr float kAiDefenseInterval = 1.0f;    // tactical threat scan cadence
        constexpr float kAiWaveInterval = 45.0f;       // send a wave even if undersized
        constexpr int   kAiMaxWorkers = 6;             // economy worker cap
        constexpr int   kAiWaveArmySize = 6;           // launch once this many idle soldiers mass
        constexpr float kAiDefenseRadius = 420.0f;
    }

    std::shared_ptr<model::Building> GameLogicManager::findMainBuilding(int teamId) const {
        for (const auto& element : m_world.getElements()) {
            auto building = std::dynamic_pointer_cast<model::Building>(element);
            if (building &&
                building->isMainBuilding() &&
                building->getTeamId() == teamId &&
                building->getAction() != model::ActionType::Dead) {
                return building;
            }
        }
        return nullptr;
    }

    std::shared_ptr<model::Building> GameLogicManager::findArmyProducer(
        const int teamId, const bool requireComplete) const {
        for (const auto& element : m_world.getElements()) {
            auto building = std::dynamic_pointer_cast<model::Building>(element);
            if (building &&
                building->producesArmy() &&
                building->getTeamId() == teamId &&
                building->getAction() != model::ActionType::Dead &&
                (!requireComplete || building->isComplete())) {
                return building;
            }
        }
        return nullptr;
    }

    std::shared_ptr<model::Unit> GameLogicManager::findIdleWorker(const int teamId) const {
        for (const auto& element : m_world.getElements()) {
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

    int GameLogicManager::countCombatUnits(const int teamId, const bool idleOnly) const {
        int count = 0;
        for (const auto& element : m_world.getElements()) {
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

    int GameLogicManager::countMainBuildings(int teamId) const {
        int count = 0;
        for (const auto& element : m_world.getElements()) {
            auto building = std::dynamic_pointer_cast<model::Building>(element);
            if (building &&
                building->isMainBuilding() &&
                building->getTeamId() == teamId &&
                building->getAction() != model::ActionType::Dead) {
                ++count;
            }
        }
        return count;
    }

    model::Vector2D GameLogicManager::aiRallyPoint() const {
        const auto enemyHall = findMainBuilding(model::TeamId::Enemy);
        const auto playerHall = findMainBuilding(model::TeamId::Player);
        if (enemyHall && playerHall) {
            const auto a = enemyHall->getPosition();
            const auto b = playerHall->getPosition();
            return { a.x * 0.65f + b.x * 0.35f, a.y * 0.65f + b.y * 0.35f };
        }
        return enemyHall ? enemyHall->getPosition() : model::Vector2D{ 0.0f, 0.0f };
    }

    std::optional<model::Vector2D> GameLogicManager::findBuildSiteNear(
        const model::Vector2D& center, const data::BuildingStaticData& data) const {
        const auto& tf = m_world.gridTransform();
        const auto centerCell = tf.worldToGrid(center);
        for (int radius = 5; radius <= 14; ++radius) {
            for (int dy = -radius; dy <= radius; ++dy) {
                for (int dx = -radius; dx <= radius; ++dx) {
                    if (std::max(std::abs(dx), std::abs(dy)) != radius) {
                        continue;
                    }
                    const int originX = centerCell.x + dx - data.footprintWidth / 2;
                    const int originY = centerCell.y + dy - data.footprintHeight / 2;
                    if (!canPlaceBuilding(originX, originY, data.footprintWidth, data.footprintHeight)) {
                        continue;
                    }
                    const float halfW = data.footprintWidth * tf.tileSize * 0.5f;
                    const float halfH = data.footprintHeight * tf.tileSize * 0.5f;
                    const model::Vector2D originCenter =
                        tf.gridToWorldCenter(path::GridPos{ originX, originY });
                    return model::Vector2D {
                        originCenter.x - tf.tileSize * 0.5f + halfW,
                        originCenter.y - tf.tileSize * 0.5f + halfH
                    };
                }
            }
        }
        return std::nullopt;
    }

    bool GameLogicManager::tryStartAiBarracks() {
        if (findArmyProducer(model::TeamId::Enemy, false)) {
            return false;
        }
        auto worker = findIdleWorker(model::TeamId::Enemy);
        auto townHall = findMainBuilding(model::TeamId::Enemy);
        if (!worker || !townHall) {
            return false;
        }

        const auto data = core::data::buildingStaticDataFor(model::BuildingType::Barracks);
        if (!hasBuildingRequirements(model::TeamId::Enemy, data)) {
            return false;
        }

        auto resources = m_world.playerResources(model::TeamId::Enemy);
        if (!resources.canAfford(data.cost())) {
            return false;
        }

        const auto sitePos = findBuildSiteNear(townHall->getPosition(), data);
        if (!sitePos) {
            return false;
        }

        auto site = std::make_shared<model::Building>(
            model::BuildingType::Barracks, *sitePos, model::TeamId::Enemy);
        site->beginConstruction(data.buildTimeSeconds, data.maxHp * 0.1f);
        site->setRallyPoint(aiRallyPoint());
        registerBuildingSpawn(*site);
        m_world.addElement(site);
        resources.pay(data.cost());
        m_world.setPlayerResources(model::TeamId::Enemy, resources);
        worker->buildAt(site.get());
        world::emitEffect(m_world, world::EffectType::ConstructionDust, *sitePos, 72.0f, 0.65f);
        return true;
    }

    void GameLogicManager::updateAI(float dt) {
        if (m_world.gameResult() != core::world::GameResult::InProgress) {
            return;
        }

        updateAiBuildOrder();
        updateAiProduction(dt);
        updateAiWorkers(dt);
        // Passive (portfolio) mode skips the offensive passes so the enemy never
        // sorties or waves against the player.
        if (!kAiPassive) {
            updateAiDefense(dt);
            updateAiWaves(dt);
        }
    }

    void GameLogicManager::updateAiBuildOrder() {
        const auto barracks = findArmyProducer(model::TeamId::Enemy, false);
        const int combat = countCombatUnits(model::TeamId::Enemy, false);
        if (!barracks) {
            m_aiState = combat > 0 ? AiBuildOrderState::Rebuild : AiBuildOrderState::BuildBarracks;
            tryStartAiBarracks();
        } else if (combat >= kAiWaveArmySize) {
            m_aiState = AiBuildOrderState::Attack;
        } else if (combat > 0 || findArmyProducer(model::TeamId::Enemy, true)) {
            m_aiState = AiBuildOrderState::ProduceArmy;
        } else {
            m_aiState = AiBuildOrderState::Gather;
        }
        emitStateFeedback();
    }

    void GameLogicManager::updateAiProduction(const float dt) {
        m_aiProduceTimer += dt;
        if (m_aiProduceTimer < kAiProduceInterval) {
            return;
        }
        m_aiProduceTimer = 0.f;

        auto resources = m_world.playerResources(model::TeamId::Enemy);

        int workerCount = 0;
        for (const auto& element : m_world.getElements()) {
            auto unit = std::dynamic_pointer_cast<model::Unit>(element);
            if (unit && unit->getTeamId() == model::TeamId::Enemy &&
                unit->canGather() && unit->getAction() != model::ActionType::Dead) {
                ++workerCount;
            }
        }

        // Train from idle production buildings, paying from the enemy pool. Workers
        // grow the economy up to a cap; barracks keep warriors coming for waves.
        for (const auto& element : m_world.getElements()) {
            auto building = std::dynamic_pointer_cast<model::Building>(element);
            if (!building ||
                building->getTeamId() != model::TeamId::Enemy ||
                !building->isComplete() ||
                building->getAction() == model::ActionType::Dead ||
                building->trainQueueSize() > 0) {
                continue;
            }

            // 병력을 생산하지 않는 건물은 경제 건물이다 — 일꾼 상한을 적용하고
            // 집결점을 주지 않는다. "타운홀인가"가 아니라 "무엇을 생산하는가"로 가른다.
            ::rts::UnitType unitType;
            if (!building->producesArmy()) {
                if (workerCount >= kAiMaxWorkers) continue;
            } else {
                building->setRallyPoint(aiRallyPoint());
            }
            unitType = defaultUnitFor(building->buildingType());

            const auto cost = core::data::unitStaticDataFor(unitType).cost();
            if (resources.canAfford(cost) && building->trainUnit(unitType)) {
                resources.pay(cost);
                if (unitType == ::rts::UnitType::Worker) {
                    ++workerCount;
                }
            }
        }

        m_world.setPlayerResources(model::TeamId::Enemy, resources);
    }

    void GameLogicManager::updateAiWorkers(const float dt) {
        m_aiGatherTimer += dt;
        if (m_aiGatherTimer < kAiGatherInterval) {
            return;
        }
        m_aiGatherTimer = 0.f;

        for (const auto& element : m_world.getElements()) {
            auto worker = std::dynamic_pointer_cast<model::Unit>(element);
            if (!worker ||
                worker->getTeamId() != model::TeamId::Enemy ||
                !worker->canGather() ||
                worker->getAction() != model::ActionType::Idle) {
                continue;
            }

            auto resource = findClosestAvailableResource(
                m_world.playerResources(model::TeamId::Enemy).wood < 120
                    ? model::ResourceNode::ResourceType::Wood
                    : model::ResourceNode::ResourceType::Gold,
                *worker);
            if (!resource) {
                resource = findClosestAvailableResource(
                    model::ResourceNode::ResourceType::Wood, *worker);
            }
            if (!resource) {
                continue;
            }

            auto dropOff = findClosestDropOffFor(*worker);
            if (dropOff) {
                worker->gather(resource.get(), dropOff.get());
            }
        }
    }

    void GameLogicManager::updateAiDefense(const float dt) {
        m_aiDefenseTimer += dt;
        if (m_aiDefenseTimer < kAiDefenseInterval) {
            return;
        }
        m_aiDefenseTimer = 0.0f;

        std::optional<model::Vector2D> threatPos;
        for (const auto& element : m_world.getElements()) {
            auto building = std::dynamic_pointer_cast<model::Building>(element);
            if (!building ||
                building->getTeamId() != model::TeamId::Enemy ||
                building->getAction() == model::ActionType::Dead) {
                continue;
            }
            for (const auto& nearby : world::queryRadius(
                     m_world, building->getPosition(), kAiDefenseRadius)) {
                auto unit = std::dynamic_pointer_cast<model::Unit>(nearby);
                if (unit &&
                    unit->getTeamId() == model::TeamId::Player &&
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

        for (const auto& element : m_world.getElements()) {
            auto unit = std::dynamic_pointer_cast<model::Unit>(element);
            if (unit &&
                unit->getTeamId() == model::TeamId::Enemy &&
                unit->countsAsArmy() &&
                unit->getAction() == model::ActionType::Idle) {
                m_movement.issueAttackMove(m_world, *unit, *threatPos);
            }
        }
        world::emitSound(m_world, world::SoundCue::AttackOrder, *threatPos, 34.0f);
    }

    void GameLogicManager::updateAiWaves(const float dt) {
        m_aiWaveTimer += dt;

        int idleSoldiers = 0;
        for (const auto& element : m_world.getElements()) {
            auto unit = std::dynamic_pointer_cast<model::Unit>(element);
            if (unit &&
                unit->getTeamId() == model::TeamId::Enemy &&
                unit->countsAsArmy() &&
                unit->getAction() == model::ActionType::Idle) {
                ++idleSoldiers;
            }
        }

        // Attack once a real force has massed, or after the timeout so a stalled
        // economy still eventually pressures the player.
        const bool massReady = idleSoldiers >= kAiWaveArmySize;
        const bool timedOut = m_aiWaveTimer >= kAiWaveInterval;
        if ((!massReady && !timedOut) || idleSoldiers == 0) {
            if (idleSoldiers > 0) {
                const auto rally = aiRallyPoint();
                for (const auto& element : m_world.getElements()) {
                    auto unit = std::dynamic_pointer_cast<model::Unit>(element);
                    if (unit &&
                        unit->getTeamId() == model::TeamId::Enemy &&
                        unit->countsAsArmy() &&
                        unit->getAction() == model::ActionType::Idle &&
                        distanceSq(unit->getPosition(), rally) > 80.0f * 80.0f) {
                        m_movement.issueMove(m_world, *unit, rally, false);
                    }
                }
            }
            return;
        }
        m_aiWaveTimer = 0.f;

        auto target = findMainBuilding(model::TeamId::Player);
        if (!target) {
            return;
        }
        for (const auto& element : m_world.getElements()) {
            auto unit = std::dynamic_pointer_cast<model::Unit>(element);
            if (unit &&
                unit->getTeamId() == model::TeamId::Enemy &&
                unit->countsAsArmy() &&
                unit->getAction() == model::ActionType::Idle) {
                m_movement.issueAttackMove(m_world, *unit, target->getPosition());
            }
        }
        world::emitSound(m_world, world::SoundCue::AttackOrder, target->getPosition(), 42.0f);
    }

    void GameLogicManager::checkVictoryDefeat() {
        if (m_world.gameResult() != core::world::GameResult::InProgress) {
            return;
        }

        const int playerHalls = countMainBuildings(model::TeamId::Player);
        const int enemyHalls = countMainBuildings(model::TeamId::Enemy);

        if (playerHalls == 0) {
            m_world.setGameResult(core::world::GameResult::Defeat);
            world::emitSound(m_world, world::SoundCue::Defeat, {}, 80.0f);
            saveReplayToAppData();
        } else if (enemyHalls == 0) {
            m_world.setGameResult(core::world::GameResult::Victory);
            world::emitSound(m_world, world::SoundCue::Victory, {}, 80.0f);
            saveReplayToAppData();
        }
    }
}

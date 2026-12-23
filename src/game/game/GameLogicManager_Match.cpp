#include "GameLogicManagerInternal.hpp"

#include <axiontela/io/FileIo.hpp>

namespace rts::core::manager {
    using namespace glm_detail;

    // =========================================================
    // Match lifecycle
    // =========================================================
    void GameLogicManager::setupInitialWorld(const std::string& mapPath) {
        // Scenario maps are runtime data. Keeping the selected path here lets replay
        // playback rebuild the same initial world instead of always using default.
        m_currentMapPath = mapPath.empty() ? defaultMapPath() : mapPath;
        const auto map = core::map::loadMap(m_currentMapPath);

        applyMapTerrain(m_world, map);

        const auto makeResources = [](int gold, int wood) {
            core::model::PlayerResourceState r {};
            r.gold = gold;
            r.wood = wood;
            r.foodUsed = 0;
            r.foodCapacity = 20;
            r.army = 0;
            return r;
        };
        m_world.setPlayerResources(core::model::TeamId::Player,
            makeResources(map.playerGold, map.playerWood));
        m_world.setPlayerResources(core::model::TeamId::Enemy,
            makeResources(map.enemyGold, map.enemyWood));

        for (const auto& b : map.buildings) {
            auto building = std::make_shared<core::model::Building>(b.type, b.position, b.teamId);
            registerBuildingSpawn(*building);
            m_world.addElement(building);
        }

        for (const auto& u : map.units) {
            auto unit = std::make_shared<core::model::Unit>(u.type);
            unit->setPosition(u.position);
            unit->setTeamId(u.teamId);
            m_world.addElement(unit);
        }

        for (const auto& r : map.resources) {
            const auto data = core::data::resourceStaticDataFor(r.type);
            auto node = std::make_shared<core::model::ResourceNode>(
                r.position, data.resourceType, data.initialAmount,
                data.gatherAmountPerTrip, data.gatherDurationSeconds, data.maxGatherers);
            m_world.addElement(node);
        }
    }

    void GameLogicManager::restartMatch() {
        auto lock = m_world.acquireWriteLock();
        m_world.resetForNewMatch();
        m_selection.clear();
        m_movement.reset();
        m_pendingSpawns.clear();
        m_aiProduceTimer = 0.f;
        m_aiGatherTimer = 0.f;
        m_aiWaveTimer = 0.f;
        m_aiDefenseTimer = 0.f;
        m_aiState = AiBuildOrderState::Opening;
        m_lastFeedbackAiState = AiBuildOrderState::Opening;
        m_feedbackSnapshots.clear();
        m_simFrozen = false;
        world::resetRuntimeServices(m_world);
        setupInitialWorld(m_currentMapPath.empty() ? defaultMapPath() : m_currentMapPath);
        world::rebuildSpatialIndex(m_world);
    }

    std::string GameLogicManager::quickSavePath() {
        return std::string(core::data::DataRoot) + "/saves/quicksave.json";
    }

    std::string GameLogicManager::defaultMapPath() {
        // Portfolio showcase scenario (data/maps/portfolio.tmx; portfolio.json is
        // the same layout). Revert to "/maps/tiled_skirmish.tmx" for the original.
        return std::string(core::data::DataRoot) + "/maps/portfolio.tmx";
    }

    // ── Headless / tooling ──────────────────────────────────────────────────
    // 기존 private 수명주기 API로 넘기는 얇은 전달자. 동작을 바꾸지 않는다.
    // startReplayFrom 과 같은 패턴으로, m_currentMapPath 를 먼저 세우고
    // restartMatch() 가 그 경로에서 월드를 다시 만들게 한다.
    void GameLogicManager::loadMatch(const std::string& mapPath) {
        m_replayMode = ReplayMode::Off;
        m_replaySaved = true;   // 도구 실행은 리플레이를 자동 저장하지 않는다
        m_currentMapPath = mapPath.empty() ? defaultMapPath() : mapPath;
        restartMatch();
    }

    bool GameLogicManager::saveMatch(const std::string& path) {
        return saveGame(path);
    }

    bool GameLogicManager::loadMatchFrom(const std::string& path) {
        return loadGame(path);
    }

    void GameLogicManager::playReplay(const std::string& path) {
        startReplayFrom(path);
    }

    void GameLogicManager::startRecording() {
        beginRecording();
    }

    bool GameLogicManager::saveGame(const std::string& path) {
        using json = nlohmann::json;
        json doc;
        {
            auto lock = m_world.acquireReadLock();
            doc["version"] = 2;
            doc["map"] = m_currentMapPath.empty() ? defaultMapPath() : m_currentMapPath;
            doc["tick"] = static_cast<std::uint64_t>(m_world.currentTick());
            doc["worldHash"] = m_world.worldHash();
            doc["gameResult"] = static_cast<int>(m_world.gameResult());
            doc["ai"] = {
                { "state", static_cast<int>(m_aiState) },
                { "produceTimer", m_aiProduceTimer },
                { "gatherTimer", m_aiGatherTimer },
                { "waveTimer", m_aiWaveTimer },
                { "defenseTimer", m_aiDefenseTimer }
            };

            json players = json::array();
            for (const int team : { core::model::TeamId::Player, core::model::TeamId::Enemy }) {
                const auto& r = m_world.playerResources(team);
                players.push_back({
                    { "team", team }, { "gold", r.gold }, { "wood", r.wood },
                    { "foodUsed", r.foodUsed }, { "foodCapacity", r.foodCapacity }, { "army", r.army }
                });
            }
            doc["players"] = players;

            json entities = json::array();
            for (const auto& el : m_world.getElements()) {
                auto ge = std::dynamic_pointer_cast<core::model::IGameElement>(el);
                if (!ge || ge->getAction() == core::model::ActionType::Dead) {
                    continue;
                }
                const auto pos = ge->getPosition();
                json entity {
                    { "saveId", entityRef(ge->entityId()) },
                    { "position", vecJson(pos) },
                    { "team", ge->getTeamId() }
                };
                if (auto u = std::dynamic_pointer_cast<core::model::Unit>(el)) {
                    entity["kind"] = "unit";
                    entity["type"] = typeIdJson(u->unitType());
                    entity["hp"] = u->getHp();
                    entity["runtime"] = unitRuntimeJson(u->runtimeState());
                } else if (auto b = std::dynamic_pointer_cast<core::model::Building>(el)) {
                    entity["kind"] = "building";
                    entity["type"] = typeIdJson(b->buildingType());
                    entity["hp"] = b->getHp();
                    entity["runtime"] = buildingRuntimeJson(b->runtimeState());
                } else if (auto rn = std::dynamic_pointer_cast<core::model::ResourceNode>(el)) {
                    entity["kind"] = "resource";
                    entity["type"] = typeIdJson(rn->type());
                    entity["totalAmount"] = rn->totalAmount();
                    entity["remaining"] = rn->remaining();
                    entity["gatherAmount"] = rn->gatherAmountPerTrip();
                    entity["gatherDurationSeconds"] = rn->gatherDurationSeconds();
                    entity["maxGatherers"] = rn->maxGatherers();
                } else {
                    continue;
                }
                entities.push_back(std::move(entity));
            }
            doc["entities"] = entities;
        }

        std::error_code ec;
        std::filesystem::create_directories(std::filesystem::path(path).parent_path(), ec);
        // Written beside the target and renamed, so a crash never leaves a torn save.
        if (const auto written = axiontela::io::writeFileAtomic(path, doc.dump(2)); !written) {
            std::cerr << "[SaveGame] cannot write " << path << ": "
                      << written.error().describe() << "\n";
            return false;
        }
        std::cout << "[SaveGame] saved to " << path << "\n";
        return true;
    }

    bool GameLogicManager::loadGame(const std::string& path) {
        using json = nlohmann::json;
        std::ifstream in { std::filesystem::path(path) };
        if (!in) {
            std::cerr << "[LoadGame] cannot open " << path << "\n";
            return false;
        }
        json doc;
        try {
            in >> doc;
        } catch (const std::exception& e) {
            std::cerr << "[LoadGame] parse error: " << e.what() << "\n";
            return false;
        }

        auto lock = m_world.acquireWriteLock();
        // Mirror restartMatch's teardown, then rebuild from the snapshot instead of
        // the map's initial layout.
        m_world.resetForNewMatch();
        m_selection.clear();
        m_movement.reset();
        m_pendingSpawns.clear();
        m_aiProduceTimer = 0.f;
        m_aiGatherTimer = 0.f;
        m_aiWaveTimer = 0.f;
        m_aiDefenseTimer = 0.f;
        m_aiState = AiBuildOrderState::Opening;
        m_lastFeedbackAiState = AiBuildOrderState::Opening;
        m_feedbackSnapshots.clear();
        m_simFrozen = false;
        world::resetRuntimeServices(m_world);

        m_currentMapPath = doc.value("map", m_currentMapPath.empty() ? defaultMapPath() : m_currentMapPath);
        const auto map = core::map::loadMap(m_currentMapPath);
        applyMapTerrain(m_world, map);

        for (const auto& p : doc.value("players", json::array())) {
            core::model::PlayerResourceState r {};
            r.gold = p.value("gold", r.gold);
            r.wood = p.value("wood", r.wood);
            r.foodUsed = p.value("foodUsed", 0);
            r.foodCapacity = p.value("foodCapacity", 0);
            r.army = p.value("army", 0);
            m_world.setPlayerResources(p.value("team", core::model::TeamId::Neutral), r);
        }

        std::unordered_map<std::uint64_t, core::ecs::EntityId> entityRemap;
        std::vector<std::pair<std::shared_ptr<core::model::Unit>, json>> pendingUnitRuntime;
        std::vector<std::pair<std::shared_ptr<core::model::Building>, json>> pendingBuildingRuntime;

        if (doc.contains("entities")) {
            for (const auto& e : doc.value("entities", json::array())) {
                const std::string kind = e.value("kind", std::string {});
                const auto oldId = entityIdFromJson(e.value("saveId", json::object()));
                const auto pos = vecFromJson(e.value("position", json::object()));
                const int team = e.value("team", core::model::TeamId::Neutral);

                std::shared_ptr<core::model::IGameElement> created;
                if (kind == "building") {
                    const auto type = buildingTypeFromJson(e.value("type", json(0)));
                    auto building = std::make_shared<core::model::Building>(type, pos, team);
                    registerBuildingSpawn(*building);
                    building->setHp(e.value("hp", building->getMaxHp()));
                    created = building;
                    pendingBuildingRuntime.emplace_back(building, e.value("runtime", json::object()));
                } else if (kind == "unit") {
                    auto unit = std::make_shared<core::model::Unit>(
                        unitTypeFromJson(e.value("type", json(0))));
                    unit->setPosition(pos);
                    unit->setTeamId(team);
                    unit->setHp(e.value("hp", unit->getMaxHp()));
                    created = unit;
                    pendingUnitRuntime.emplace_back(unit, e.value("runtime", json::object()));
                } else if (kind == "resource") {
                    const auto type = resourceTypeFromJson(e.value("type", json(0)));
                    const auto data = core::data::resourceStaticDataFor(type);
                    auto node = std::make_shared<core::model::ResourceNode>(
                        pos,
                        type,
                        e.value("totalAmount", data.initialAmount),
                        e.value("gatherAmount", data.gatherAmountPerTrip),
                        e.value("gatherDurationSeconds", data.gatherDurationSeconds),
                        e.value("maxGatherers", data.maxGatherers));
                    node->setRemaining(e.value("remaining", data.initialAmount));
                    created = node;
                }

                if (created) {
                    m_world.addElement(created);
                    if (core::ecs::isValid(oldId)) {
                        entityRemap[entityKey(oldId)] = created->entityId();
                    }
                }
            }

            for (const auto& [building, runtime] : pendingBuildingRuntime) {
                building->restoreRuntimeState(buildingRuntimeFromJson(runtime));
            }
            for (const auto& [unit, runtime] : pendingUnitRuntime) {
                unit->restoreRuntimeState(unitRuntimeFromJson(runtime, entityRemap));
            }
        } else {
            for (const auto& b : doc.value("buildings", json::array())) {
                const auto type = static_cast<core::model::BuildingType>(b.value("type", 0));
                const core::model::Vector2D pos { b.value("x", 0.0f), b.value("y", 0.0f) };
                const int team = b.value("team", core::model::TeamId::Neutral);
                auto building = std::make_shared<core::model::Building>(type, pos, team);
                registerBuildingSpawn(*building);
                building->setHp(b.value("hp", building->getMaxHp()));
                if (!b.value("completed", true)) {
                    const auto data = core::data::buildingStaticDataFor(type);
                    building->beginConstruction(data.buildTimeSeconds, building->getHp());
                }
                m_world.addElement(building);
                for (const auto& q : b.value("queue", json::array())) {
                    building->trainUnit(static_cast<::rts::UnitType>(q.get<int>()));
                }
            }

            for (const auto& u : doc.value("units", json::array())) {
                auto unit = std::make_shared<core::model::Unit>(
                    static_cast<::rts::UnitType>(u.value("type", 0)));
                unit->setPosition({ u.value("x", 0.0f), u.value("y", 0.0f) });
                unit->setTeamId(u.value("team", core::model::TeamId::Neutral));
                unit->setHp(u.value("hp", unit->getMaxHp()));
                m_world.addElement(unit);
            }

            for (const auto& r : doc.value("resources", json::array())) {
                const auto data = core::data::resourceStaticDataFor(
                    static_cast<core::model::ResourceNode::ResourceType>(r.value("type", 0)));
                const core::model::Vector2D pos { r.value("x", 0.0f), r.value("y", 0.0f) };
                auto node = std::make_shared<core::model::ResourceNode>(
                    pos, data.resourceType, data.initialAmount,
                    data.gatherAmountPerTrip, data.gatherDurationSeconds, data.maxGatherers);
                node->setRemaining(r.value("remaining", data.initialAmount));
                m_world.addElement(node);
            }
        }

        if (const auto ai = doc.value("ai", json::object()); !ai.empty()) {
            m_aiState = static_cast<AiBuildOrderState>(ai.value("state", 0));
            m_aiProduceTimer = ai.value("produceTimer", 0.0f);
            m_aiGatherTimer = ai.value("gatherTimer", 0.0f);
            m_aiWaveTimer = ai.value("waveTimer", 0.0f);
            m_aiDefenseTimer = ai.value("defenseTimer", 0.0f);
            m_lastFeedbackAiState = m_aiState;
        }

        m_world.setGameResult(static_cast<core::world::GameResult>(
            doc.value("gameResult", static_cast<int>(core::world::GameResult::InProgress))));
        m_world.setCurrentTick(static_cast<core::sim::TickCount>(doc.value("tick", 0ull)));
        world::rebuildSpatialIndex(m_world);
        recomputeSupply();
        m_world.updateFog();

        if (doc.contains("worldHash")) {
            const auto expected = doc.value("worldHash", 0ull);
            const auto actual = m_world.worldHash();
            if (expected == actual) {
                std::cout << "[LoadGame] world hash matched " << actual << "\n";
            } else {
                std::cerr << "[LoadGame] world hash changed after load: saved "
                          << expected << ", loaded " << actual
                          << " (check EntityId gaps, transient pathing, or unsaved sim fields)\n";
            }
        }

        std::cout << "[LoadGame] loaded from " << path << "\n";
        return true;
    }
}

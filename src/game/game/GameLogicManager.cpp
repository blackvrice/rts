#include "game/game/GameLogicManager.hpp"

#include <algorithm>
#include <ctime>
#include <exception>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>
#include <type_traits>
#include <utility>

#include <axiontela/io/FileIo.hpp>
#include <nlohmann/json.hpp>

#include "core/app/SessionContext.hpp"
#include "core/command/LogicCommand.hpp"
#include "core/data/DataPaths.hpp"
#include "core/data/DataRegistry.hpp"
#include "core/data/ResourceStaticData.hpp"
#include "core/map/MapData.hpp"
#include "core/model/Building.hpp"
#include "core/model/PlayerResourceState.hpp"
#include "core/model/ResourceNode.hpp"
#include "core/model/Unit.hpp"
#include "core/sim/SimVersion.hpp"
#include "core/world/GameWorld.hpp"
#include "core/world/WorldRuntimeServices.hpp"
#include "game/game/systems/AbilitySystem.hpp"
#include "game/game/systems/ConstructionSystem.hpp"
#include "game/game/systems/BuildingMendSystem.hpp"
#include "game/game/systems/ConversionSystem.hpp"
#include "game/game/systems/FusionSystem.hpp"
#include "game/game/systems/GameplayQueries.hpp"
#include "game/game/systems/RemainsSystem.hpp"
#include "game/game/systems/ResearchSystem.hpp"
#include "game/game/systems/RiftSystem.hpp"
#include "game/game/systems/RepairSystem.hpp"
#include "game/game/systems/SkillSystem.hpp"
#include "game/game/systems/MatchRules.hpp"
#include "game/game/systems/MatchSnapshot.hpp"

namespace {
    void applyMapTerrain(
        rts::core::world::GameWorld& world,
        const rts::core::map::MapData& map) {
        world.initTileMap(map.width, map.height, map.tileSize);
        world.blockTiles(map.blockedTiles);
        world.setLevels(map.levels);
        world.setScenery(map.scenery);
    }

    const char* resultName(const rts::core::world::GameResult result) {
        using rts::core::world::GameResult;
        switch (result) {
            case GameResult::Victory: return "victory";
            case GameResult::Defeat: return "defeat";
            case GameResult::InProgress: return "in_progress";
        }
        return "unknown";
    }
}

namespace rts::core::manager {
    GameLogicManager::GameLogicManager(
        command::LogicCommandBus &bus,
        command::LogicCommandRouter &router,
        core::world::GameWorld &world,
        core::app::MatchConfig config)
        : ILogicManager(bus, router), m_world(world), m_config(std::move(config)) {
        // Populate the initial match state. Extracted into setupInitialWorld so a
        // restart can rebuild the same starting position.
        {
            auto lock = m_world.acquireWriteLock();
            setupInitialWorld(m_config.mapPath.empty() ? defaultMapPath() : m_config.mapPath);
        }

        // If the lobby asked us to play back a specific replay or to go on from the
        // save, load it now; otherwise record this live match so it can be reviewed
        // afterwards. A save that cannot be loaded leaves the player in a new match.
        auto& session = core::app::SessionContext::instance();
        const bool fromSave = session.takeSaveToContinue();
        if (auto replay = session.takeReplayToPlay()) {
            startReplayFrom(*replay);
        } else if (fromSave && loadQuickSave()) {
            // Not recorded: a replay starts at the first tick of its map.
        } else if (m_config.recordReplay) {
            beginRecording();
        }

        registerCommandHandlers();
    }

    // Orders that a unit follows at once, so that it stops preparing its ability for them.
    template <typename Command>
    constexpr bool breaksOffCasts =
        std::is_same_v<Command, command::MoveCommand> || std::is_same_v<Command, command::AttackCommand> ||
        std::is_same_v<Command, command::AttackMoveCommand> || std::is_same_v<Command, command::GatherCommand> ||
        std::is_same_v<Command, command::RepairCommand> || std::is_same_v<Command, command::PatrolCommand> ||
        std::is_same_v<Command, command::StopCommand> || std::is_same_v<Command, command::HoldPositionCommand>;

    template <typename Command, typename Handler>
    void GameLogicManager::onOrder(Handler handler) {
        m_router.on<Command>([this, handler](const Command& cmd) {
            if (!acceptPlayerCommand(cmd)) return;
            auto lock = m_world.acquireWriteLock();
            if (inputLocked()) return;
            // Enemies and allies can be selected too, to look at them.
            auto own = m_selection.ownedBy(m_world.localPlayerId());
            if constexpr (!std::is_same_v<Command, command::StopCommand>) {
                // Those that are becoming another kind of unit only listen to a stop.
                std::erase_if(own, [](const auto& weak) {
                    const auto unit = std::dynamic_pointer_cast<core::model::Unit>(weak.lock());
                    return unit && (unit->isConverting() || unit->isReshaping());
                });
            }
            if (own.empty()) return;
            if constexpr (breaksOffCasts<Command>) {
                bool queued = false;
                if constexpr (requires { cmd.append(); }) queued = cmd.append();
                for (const auto& weak : own) {
                    const auto unit = std::dynamic_pointer_cast<core::model::Unit>(weak.lock());
                    if (unit && !queued) unit->callOffCast();
                }
            }
            handler(own, cmd);
        });
    }

    void GameLogicManager::registerCommandHandlers() {
        m_router.on<command::SelectCommand>([this](const command::SelectCommand &cmd) {
            if (!acceptPlayerCommand(cmd)) return;
            auto lock = m_world.acquireWriteLock();
            if (cmd.sameType()) {
                const auto a = cmd.area();
                const core::model::Vector2D point {
                    (a.left() + a.right()) * 0.5f,
                    (a.top() + a.bottom()) * 0.5f
                };
                m_selection.selectSameType(m_world, point, cmd.additive());
            } else {
                m_selection.selectInArea(m_world, cmd.area(), cmd.additive());
            }
            world::emitSound(m_world, world::SoundCue::Select, {}, 46.0f);
        });

        // Restart is accepted only once the match is decided (the result screen).
        m_router.on<command::RestartCommand>([this](const command::RestartCommand &) {
            if (m_world.gameResult() != core::world::GameResult::InProgress) {
                restartMatch();
                if (m_config.recordReplay) {
                    beginRecording();  // a fresh match records from the start again
                }
            }
        });

        // Select a single entity by handle (multi-selection portrait click).
        m_router.on<command::SelectEntityCommand>([this](const command::SelectEntityCommand &cmd) {
            if (!acceptPlayerCommand(cmd)) return;
            auto lock = m_world.acquireWriteLock();
            const core::ecs::EntityId id{ cmd.index(), cmd.generation() };
            if (auto element = m_world.resolve(id)) {
                SelectionSystem::SelectedList one;
                one.push_back(element);
                m_selection.replaceSelected(std::move(one));
            }
        });

        m_router.on<command::SelectArmyCommand>([this](const command::SelectArmyCommand &cmd) {
            if (!acceptPlayerCommand(cmd)) return;
            auto lock = m_world.acquireWriteLock();
            m_selection.selectArmy(m_world);
        });

        // Quick-save / quick-load to a fixed slot (F5 / F9).
        m_router.on<command::SaveGameCommand>([this](const command::SaveGameCommand &) {
            const bool saved = saveGame(quickSavePath());
            auto lock = m_world.acquireWriteLock();
            world::emitSaveNotice(m_world, saved ? world::SaveNotice::Saved : world::SaveNotice::NotSaved);
        });
        m_router.on<command::LoadGameCommand>([this](const command::LoadGameCommand &) {
            loadQuickSave();
        });

        m_router.on<command::PauseGameCommand>([this](const command::PauseGameCommand &) {
            m_paused = true;
        });
        m_router.on<command::ResumeGameCommand>([this](const command::ResumeGameCommand &) {
            m_paused = false;
        });
        m_router.on<command::SetGameSpeedCommand>([this](const command::SetGameSpeedCommand &cmd) {
            // Any other number could stop the thread or let it run without a rest.
            if (std::ranges::find(sim::kGameSpeeds, cmd.percent()) != sim::kGameSpeeds.end()) {
                m_speedPercent = cmd.percent();
            }
        });
        m_router.on<command::SurrenderCommand>([this](const command::SurrenderCommand &cmd) {
            if (!acceptPlayerCommand(cmd)) return;
            auto lock = m_world.acquireWriteLock();
            MatchRules::surrender(m_world);
        });

        // Replay record/play (F6 / F7).
        m_router.on<command::ToggleRecordCommand>([this](const command::ToggleRecordCommand &) {
            toggleRecording();
        });
        m_router.on<command::PlayReplayCommand>([this](const command::PlayReplayCommand &) {
            startReplay();
        });

        // Leave the match: persist the recorded replay, then return to the lobby.
        m_router.on<command::QuitToLobbyCommand>([this](const command::QuitToLobbyCommand &) {
            saveReplayToAppData();
            m_bus.push(std::make_unique<command::SceneChangeCommand>("lobby"));
        });

        // Orders reach only the player's own part of the selection (see onOrder).
        onOrder<command::MoveCommand>([this](const auto& own, const auto& cmd) {
            m_orders.move(m_world, own, cmd);
        });
        onOrder<command::AttackCommand>([this](const auto& own, const auto& cmd) {
            m_orders.attack(m_world, own, cmd);
        });
        onOrder<command::AttackMoveCommand>([this](const auto& own, const auto& cmd) {
            m_orders.attackMove(m_world, own, cmd);
        });
        onOrder<command::GatherCommand>([this](const auto& own, const auto& cmd) {
            m_orders.gather(m_world, own, cmd);
        });
        onOrder<command::RepairCommand>([this](const auto& own, const auto& cmd) {
            m_orders.repair(m_world, own, cmd);
        });
        onOrder<command::PatrolCommand>([this](const auto& own, const auto& cmd) {
            m_orders.patrol(m_world, own, cmd);
        });
        onOrder<command::StopCommand>([this](const auto& own, const auto&) {
            m_orders.stop(m_world, own);
        });
        onOrder<command::HoldPositionCommand>([this](const auto& own, const auto&) {
            m_orders.hold(own);
        });

        onOrder<command::FuseCommand>([this](const auto& own, const auto& cmd) {
            FusionSystem::fuse(m_world, own, cmd.kind());
        });
        onOrder<command::SplitCommand>([this](const auto& own, const auto&) {
            FusionSystem::split(m_world, own);
        });

        onOrder<command::AutoRepairCommand>([](const auto& own, const auto& cmd) {
            for (const auto& weak : own) {
                const auto building = std::dynamic_pointer_cast<core::model::Building>(weak.lock());
                if (building && core::data::DataRegistry::global().buildingOrDefault(building->typeId()).autoRepairRadius > 0.0f) {
                    building->setAutoRepair(cmd.on());
                }
            }
        });

        onOrder<command::MendBuildingCommand>([this](const auto& own, const auto&) {
            BuildingMendSystem::order(m_world, own);
        });
        onOrder<command::CallLaborerCommand>([this](const auto& own, const auto&) {
            RemainsSystem::orderLaborer(m_world, own, m_economy);
        });

        // Each order for production or construction goes to one building or worker of the selection.
        onOrder<command::TrainUnitCommand>([this](const auto&, const auto& cmd) {
            if (auto building = queries::nextToTrain(m_world, m_world.localPlayerId())) {
                m_production.train(m_world, *building, cmd.unit());
            }
        });
        onOrder<command::UseAbilityCommand>([this](const auto& own, const auto& cmd) {
            AbilitySystem::order(m_world, own, cmd.ability(), cmd.target());
        });
        onOrder<command::LeaveAbilityCommand>([](const auto& own, const auto& cmd) {
            AbilitySystem::leaveToUnits(own, cmd.ability(), cmd.on());
        });
        onOrder<command::DescendCommand>([this](const auto& own, const auto& cmd) {
            RiftSystem::descend(m_world, own, cmd.target());
        });
        onOrder<command::HoldPactsCommand>([this](const auto&, const auto& cmd) {
            m_world.pacts(m_world.localPlayerId()).held = cmd.on();
        });
        onOrder<command::CancelProductionCommand>([this](const auto& own, const auto&) {
            if (RiftSystem::cancel(m_world, own)) return;
            if (auto building = queries::nextToCancel(m_world, m_world.localPlayerId())) {
                m_production.cancelLast(m_world, *building);
            }
        });
        onOrder<command::BuildCommand>([this](const auto&, const auto& cmd) {
            if (auto worker = queries::selectedBuilder(m_world, m_world.localPlayerId())) {
                ConstructionSystem::orderWorkerToBuild(
                    m_world, m_production, m_movement, *worker,
                    cmd.building(), cmd.position());
            }
        });

        m_router.on<command::ControlGroupAddCommand>([this](const command::ControlGroupAddCommand &cmd) {
            if (!acceptPlayerCommand(cmd)) return;
            m_controlGroups.add(cmd.groupId(), m_selection.selected());
        });

        m_router.on<command::ControlGroupAssignCommand>([this](const command::ControlGroupAssignCommand &cmd) {
            if (!acceptPlayerCommand(cmd)) return;
            m_controlGroups.assign(cmd.groupId(), m_selection.selected());
        });

        m_router.on<command::ControlGroupSelectCommand>([this](const command::ControlGroupSelectCommand &cmd) {
            if (!acceptPlayerCommand(cmd)) return;
            auto lock = m_world.acquireWriteLock();
            m_selection.replaceSelected(m_controlGroups.select(cmd.groupId()));
        });
    }

    void GameLogicManager::update() {
        // Logic-level update hook for future AI and state transitions.
    }

    void GameLogicManager::tick(float dt) {
        // A finished replay freezes on its final frame: no further simulation, and
        // input stays locked (replayActive) until the viewer leaves to the lobby.
        if (m_simFrozen || m_paused) {
            return;
        }
        // Playback: re-dispatch the recorded commands for this tick before the world
        // lock (each handler takes its own lock), matching live-command timing.
        if (m_replayMode == ReplayMode::Play) {
            applyReplayCommands(static_cast<std::uint64_t>(m_world.currentTick()));
        }
        auto lock = m_world.acquireWriteLock();

        // Fixed system order. Changing it changes simulation results (and replay
        // hashes), so treat any reordering as a gameplay change.
        m_world.advanceTick();
        world::updateRuntimeServices(m_world, dt);
        m_economy.refreshExtractors(m_world);
        ConversionSystem::refresh(m_world);
        m_economy.countCrews(m_world);
        m_auras.update(m_world);
        SkillSystem::update(m_world);
        AbilitySystem::update(m_world, m_collision, !m_config.enemyAiPassive);
        m_movement.update(m_world, dt, m_collision);
        BuildingMendSystem::update(m_world);
        RepairSystem::update(m_world);
        world::rebuildSpatialIndex(m_world);
        m_world.updateProjectiles(dt);
        m_combat.update(m_world, m_movement, m_collision, m_config.enemyAiPassive);
        // Again after the fights and the building work, for the workers that start at a new one.
        m_economy.refreshExtractors(m_world);
        m_orders.handleQueuedOrders(m_world);
        m_economy.applyReadyResourceDeliveries(m_world);
        m_economy.handleGatherRedirects(m_world);
        ConversionSystem::update(m_world, m_movement, dt);
        for (const auto& [first, second] : FusionSystem::update(m_world)) {
            // Both parts of a selected unit stay selected.
            if (first->state().selected) m_selection.addSelectedElement(*second);
        }
        RemainsSystem::update(m_world, m_movement);
        m_production.flushPendingSpawns(m_world, m_movement, m_economy);
        RiftSystem::update(m_world, m_movement, m_economy);
        ResearchSystem::update(m_world);
        m_economy.recomputeSupply(m_world);
        m_world.recordArmies();
        m_world.updateFog();
        m_economy.recordSpilledResources(m_world);
        m_feedback.capture(m_world);
        // Destroy EntityIds of units/buildings that died this tick so handles to
        // them stop validating (and recycled slots bump generation).
        m_world.pruneDeadEntities();
        for (auto& ai : m_ais) {
            ai.update(m_world, m_movement, m_production, m_economy, dt, m_config.enemyAiPassive);
        }
        // Again for the workers that the computer just called off, before the match can end.
        m_economy.recordSpilledResources(m_world);
        MatchRules::checkVictoryDefeat(m_world);
        // A surrender decides the match between two ticks, so this asks for the result and
        // not for the change. The replay is saved only once.
        if (m_world.gameResult() != core::world::GameResult::InProgress) {
            saveReplayToAppData();
        }

        updateReplayCheckpoint();
    }

    bool GameLogicManager::inputLocked() const {
        return m_world.gameResult() != core::world::GameResult::InProgress;
    }

    // =========================================================
    // Match lifecycle
    // =========================================================
    void GameLogicManager::setupInitialWorld(const std::string& mapPath) {
        // Scenario maps are runtime data. Keeping the selected path here lets replay
        // playback rebuild the same initial world instead of always using default.
        m_currentMapPath = mapPath.empty() ? defaultMapPath() : mapPath;
        const auto map = core::map::loadMap(m_currentMapPath);

        applyMapTerrain(m_world, map);
        m_world.setPlayers(buildPlayerSlots(map), m_config.localPlayerId);
        rememberAlliances(map);
        createAiControllers();

        const auto makeResources = [](int gold, int mana) {
            core::model::PlayerResourceState r {};
            r.gold = gold;
            r.mana = mana;
            r.foodUsed = 0;
            r.foodCapacity = 20;
            r.army = 0;
            return r;
        };
        for (const auto& slot : m_world.players()) {
            const auto start = map.startResourcesFor(slot.id);
            m_world.setPlayerResources(slot.id, makeResources(start.gold, start.mana));
        }

        // Nobody owns what stands on a place that stays empty.
        const auto isPlayed = [this](const int owner) {
            return owner == core::model::TeamId::Neutral || m_world.player(owner) != nullptr;
        };
        // Every race brings its own main building and workers. Everything else on a map is named
        // in one vocabulary, and the races say what stands in for it.
        const auto& registry = core::data::DataRegistry::global();
        for (const auto& b : map.buildings) {
            if (!isPlayed(b.teamId)) continue;
            const auto& race = queries::raceOf(m_world, b.teamId);
            const auto main = b.role ? registry.mainBuildingOf(race) : core::type::TypeId {};
            const auto type = main.valid() ? main : race.standInFor(b.type);
            auto building = std::make_shared<core::model::Building>(type, b.position, b.teamId);
            m_production.registerBuildingSpawn(m_world, *building);
            m_world.addElement(building);
        }

        for (const auto& u : map.units) {
            if (!isPlayed(u.teamId)) continue;
            const auto& race = queries::raceOf(m_world, u.teamId);
            const auto worker = u.role ? registry.workerOf(race) : core::type::TypeId {};
            auto unit = std::make_shared<core::model::Unit>(worker.valid() ? worker : race.standInFor(u.type));
            unit->setPosition(u.position);
            unit->setTeamId(u.teamId);
            m_world.addElement(unit);
        }

        for (const auto& r : map.resources) {
            const auto data = core::data::resourceStaticDataFor(r.type);
            auto node = std::make_shared<core::model::ResourceNode>(
                r.position, data.resourceType, data.initialAmount,
                data.gatherAmountPerTrip, data.gatherDurationSeconds, data.maxGatherers,
                data.gatherAmountWhenDepleted, data.needsExtractor);
            m_world.addElement(node);
        }
    }

    void GameLogicManager::resetMatchState() {
        m_world.resetForNewMatch();
        m_selection.clear();
        m_movement.reset();
        m_production.clear();
        m_ais.clear();
        m_feedback.clear();
        m_simFrozen = false;
        world::resetRuntimeServices(m_world);
    }

    std::vector<core::model::PlayerSlot> GameLogicManager::buildPlayerSlots(
        const core::map::MapData& map) const {
        std::vector<core::model::PlayerSlot> slots = m_config.players;
        for (const int id : map.playerIds()) {
            const bool configured = std::any_of(slots.begin(), slots.end(),
                [id](const auto& slot) { return slot.id == id; });
            if (configured) continue;
            slots.push_back(core::model::PlayerSlot {
                id,
                id,  // own alliance: free-for-all by default
                id == m_config.localPlayerId ? core::model::PlayerController::Human
                                             : core::model::PlayerController::Ai,
                core::model::defaultPlayerColor(id),
                false
            });
        }
        for (const auto& [id, alliance] : m_config.alliances) {
            for (auto& slot : slots) {
                if (slot.id == id) slot.alliance = alliance;
            }
            if (alliance == 0) std::erase_if(slots, [id](const auto& slot) { return slot.id == id; });
        }
        for (auto& slot : slots) {
            if (const auto chosen = m_config.races.find(slot.id); chosen != m_config.races.end()) {
                slot.race = chosen->second;
            } else if (!slot.race.valid() && slot.controller == core::model::PlayerController::Ai) {
                slot.race = m_config.aiRace;
            }
            slot.race = core::data::DataRegistry::global().raceOrDefault(slot.race).typeId;
        }
        return slots;
    }

    std::map<int, core::type::TypeId> GameLogicManager::matchRaces() const {
        std::map<int, core::type::TypeId> races;
        for (const auto& slot : m_world.players()) {
            races[slot.id] = slot.race;
        }
        return races;
    }

    void GameLogicManager::rememberAlliances(const core::map::MapData& map) {
        m_config.alliances.clear();
        for (const int id : map.playerIds()) m_config.alliances[id] = 0;
        for (const auto& slot : m_world.players()) m_config.alliances[slot.id] = slot.alliance;
    }

    void GameLogicManager::createAiControllers() {
        m_ais.clear();
        for (const auto& slot : m_world.players()) {
            if (slot.controller == core::model::PlayerController::Ai) {
                m_ais.emplace_back(slot.id);
            }
        }
    }

    void GameLogicManager::restartMatch() {
        auto lock = m_world.acquireWriteLock();
        resetMatchState();
        setupInitialWorld(m_currentMapPath.empty() ? defaultMapPath() : m_currentMapPath);
        world::rebuildSpatialIndex(m_world);
    }

    std::string GameLogicManager::saveDirectory() const {
        return m_config.savesFolder();
    }

    std::string GameLogicManager::quickSavePath() const {
        return m_config.quickSavePath();
    }

    std::string GameLogicManager::defaultMapPath() {
        // Portfolio showcase scenario (data/maps/portfolio.tmx; portfolio.json is
        // the same layout). Revert to "/maps/tiled_skirmish.tmx" for the original.
        return std::string(core::data::DataRoot) + "/maps/portfolio.tmx";
    }

    // ── Headless / tooling ──────────────────────────────────────────────────
    // private 수명주기 API로 넘기는 얇은 전달자. 동작을 바꾸지 않는다.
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
        return loadGame(path) == world::SaveNotice::Loaded;
    }

    void GameLogicManager::playReplay(const std::string& path) {
        startReplayFrom(path);
    }

    void GameLogicManager::startRecording() {
        beginRecording();
    }

    // =========================================================
    // Save / Load (format lives in systems/MatchSnapshot)
    // =========================================================
    bool GameLogicManager::saveGame(const std::string& path) {
        nlohmann::json doc;
        {
            auto lock = m_world.acquireWriteLock();
            // What an order since the last tick made the workers drop is in no save yet.
            m_economy.recordSpilledResources(m_world);
            nlohmann::json aiStates = nlohmann::json::array();
            for (const auto& ai : m_ais) {
                auto state = ai.toJson();
                state["player"] = ai.playerId();
                aiStates.push_back(std::move(state));
            }
            doc = snapshot::capture(
                m_world,
                m_currentMapPath.empty() ? defaultMapPath() : m_currentMapPath,
                m_config.enemyAiPassive,
                aiStates);
            // System state that lives outside the world: queued path requests and
            // trained units still waiting for room to spawn.
            doc["movement"] = m_movement.saveState(m_world);
            doc["production"] = m_production.saveState();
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

    world::SaveNotice GameLogicManager::loadGame(const std::string& path) {
        using json = nlohmann::json;
        std::ifstream in { std::filesystem::path(path) };
        if (!in) {
            std::cerr << "[LoadGame] cannot open " << path << "\n";
            return world::SaveNotice::NotLoaded;
        }
        json doc;
        try {
            in >> doc;
        } catch (const std::exception& e) {
            std::cerr << "[LoadGame] parse error: " << e.what() << "\n";
            return world::SaveNotice::NotLoaded;
        }
        if (const int version = doc.value("version", 0);
            version < snapshot::kOldestSaveVersion || version > snapshot::kSaveVersion) {
            std::cerr << "[LoadGame] " << path << " is a save of version " << version << ", not of "
                      << snapshot::kSaveVersion << "\n";
            return world::SaveNotice::OtherVersion;
        }

        auto lock = m_world.acquireWriteLock();
        // Mirror restartMatch's teardown, then rebuild from the snapshot instead of
        // the map's initial layout.
        resetMatchState();

        m_currentMapPath = doc.value("map", m_currentMapPath.empty() ? defaultMapPath() : m_currentMapPath);
        // Saves without the field keep the running match's AI mode.
        m_config.enemyAiPassive = doc.value("enemyAiPassive", m_config.enemyAiPassive);
        const auto map = core::map::loadMap(m_currentMapPath);
        applyMapTerrain(m_world, map);

        snapshot::restore(m_world, doc, [this](core::model::Building& building) {
            m_production.registerBuildingSpawn(m_world, building);
        });

        // A restart after this plays the loaded match again, not the one before it.
        m_config.races = matchRaces();
        rememberAlliances(map);
        // Slots come from the snapshot, so the AI set is rebuilt from them.
        createAiControllers();
        const auto restoreAi = [this](const int playerId, const json& state) {
            for (auto& ai : m_ais) {
                if (ai.playerId() == playerId) {
                    ai.fromJson(state);
                }
            }
        };
        if (doc.contains("ais")) {
            for (const auto& state : doc.value("ais", json::array())) {
                restoreAi(state.value("player", core::model::TeamId::Neutral), state);
            }
        } else if (const auto ai = doc.value("ai", json::object()); !ai.empty()) {
            restoreAi(core::model::TeamId::Enemy, ai);  // v2: the single enemy AI
        }
        if (doc.contains("movement")) {
            m_movement.restoreState(m_world, doc["movement"]);
        }
        if (doc.contains("production")) {
            m_production.restoreState(doc["production"]);
        }

        m_world.setGameResult(static_cast<core::world::GameResult>(
            doc.value("gameResult", static_cast<int>(core::world::GameResult::InProgress))));
        // The elements joined the world alive, so the dead still occupy their tiles.
        m_world.onCollisionChanged();
        m_world.setCurrentTick(static_cast<core::sim::TickCount>(doc.value<std::uint64_t>("tick", 0)));
        snapshot::restoreRecord(m_world, doc);
        world::rebuildSpatialIndex(m_world);
        // v4 saves are exact, so the saved economy is authoritative (a tick-0 save
        // still has the map's initial food values; the next tick recounts them).
        // Older saves derive food/army from the restored entities.
        if (doc.value("version", 0) < 4) {
            m_economy.recomputeSupply(m_world);
        }
        m_world.updateFog();

        // Older saves were hashed with a different recipe, so only the current
        // version can be compared.
        if (doc.value("version", 0) == snapshot::kSaveVersion && doc.contains("worldHash")) {
            const auto expected = doc.value<std::uint64_t>("worldHash", 0);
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
        return world::SaveNotice::Loaded;
    }

    bool GameLogicManager::loadQuickSave() {
        const std::string path = quickSavePath();
        std::error_code ec;
        auto notice = world::SaveNotice::NothingToLoad;
        if (std::filesystem::exists(path, ec)) {
            notice = loadGame(path);
        }
        if (notice == world::SaveNotice::Loaded && m_replayMode == ReplayMode::Record) {
            // A replay starts at tick 0 of its map. It cannot show a match that went on from a save.
            m_replayMode = ReplayMode::Off;
        }
        auto lock = m_world.acquireWriteLock();
        world::emitSaveNotice(m_world, notice);
        return notice == world::SaveNotice::Loaded;
    }

    // =========================================================
    // Replay
    // =========================================================
    std::string GameLogicManager::replayPath() const {
        return saveDirectory() + "/replay.json";
    }

    void GameLogicManager::toggleRecording() {
        if (m_replayMode == ReplayMode::Record) {
            m_replay.setMetadata(resultName(m_world.gameResult()),
                                 static_cast<std::uint64_t>(m_world.currentTick()));
            m_replay.save(replayPath());
            m_replayMode = ReplayMode::Off;
            std::cout << "[Replay] recording stopped and saved\n";
            return;
        }
        // Begin from a known initial state so the stream replays deterministically.
        restartMatch();
        beginRecording();
        std::cout << "[Replay] recording started\n";
    }

    void GameLogicManager::beginRecording() {
        // Caller has already set up the starting world; capture the stream from tick 0.
        m_replay.clear();
        m_replay.setMapPath(m_currentMapPath.empty() ? defaultMapPath() : m_currentMapPath);
        m_replay.setEnemyAiPassive(m_config.enemyAiPassive);
        m_replay.setRaces(matchRaces());
        m_replay.setAlliances(m_config.alliances);
        m_replay.setMetadata("in_progress", 0);
        m_replayMode = ReplayMode::Record;
        m_replaySaved = false;
        m_simFrozen = false;
        m_world.setReplayActive(false);  // live match: player input applies
    }

    void GameLogicManager::beginPlayback() {
        m_currentMapPath = m_replay.mapPath().empty() ? defaultMapPath() : m_replay.mapPath();
        // Playback must run the AI rules the replay was recorded under.
        m_config.enemyAiPassive = m_replay.enemyAiPassive();
        // One from before there were races names none: the choice made for the live match must
        // not get into it.
        m_config.races = m_replay.races();
        m_config.aiRace = {};
        m_config.alliances = m_replay.alliances();
        restartMatch();  // replay files own their map path; rewind to their start
        m_replayMode = ReplayMode::Play;
        m_replaySaved = true;  // a replayed match is never re-saved
        m_simFrozen = false;
        m_world.setReplayActive(true);  // viewer-only: ignore live player input
    }

    void GameLogicManager::startReplay() {
        core::replay::ReplayLog loaded;
        if (!loaded.load(replayPath())) {
            return;
        }
        m_replay = std::move(loaded);
        beginPlayback();
        std::cout << "[Replay] playback started on " << m_currentMapPath
                  << " (" << m_replay.lastTick() << " ticks)\n";
    }

    void GameLogicManager::startReplayFrom(const std::string& path) {
        core::replay::ReplayLog loaded;
        if (!loaded.load(path)) {
            std::cout << "[Replay] failed to load " << path << " (recording instead)\n";
            if (m_config.recordReplay) {
                beginRecording();
            }
            return;
        }
        m_replay = std::move(loaded);
        beginPlayback();
        std::cout << "[Replay] playback started from " << path
                  << " on " << m_currentMapPath
                  << " (" << m_replay.lastTick() << " ticks, result "
                  << m_replay.result() << ")\n";
    }

    void GameLogicManager::saveReplayToAppData() {
        if (m_replayMode != ReplayMode::Record || m_replaySaved) {
            return;
        }
        m_replaySaved = true;
        m_replay.setMetadata(resultName(m_world.gameResult()),
                             static_cast<std::uint64_t>(m_world.currentTick()));
        std::time_t now = std::time(nullptr);
        char stamp[32] {};
        std::strftime(stamp, sizeof(stamp), "%Y%m%d_%H%M%S", std::localtime(&now));
        const std::string path =
            core::app::SessionContext::replaysDir() + "/replay_" + stamp + ".json";
        if (m_replay.save(path)) {
            std::cout << "[Replay] saved to " << path << "\n";
        }
    }

    bool GameLogicManager::acceptPlayerCommand(const command::LogicCommand& c) {
        if (m_paused) {
            return false;
        }
        if (m_replayMode == ReplayMode::Play && !m_applyingReplay) {
            return false;  // live input is ignored while a replay plays
        }
        if (m_replayMode == ReplayMode::Record && !m_applyingReplay) {
            if (auto j = core::replay::serializeLogicCommand(c)) {
                m_replay.record(static_cast<std::uint64_t>(m_world.currentTick()), *j);
            }
        }
        return true;
    }

    void GameLogicManager::applyReplayCommands(const std::uint64_t tick) {
        const auto cmds = m_replay.commandsForTick(tick);
        if (cmds.empty()) {
            return;
        }
        // Dispatched outside the tick's world lock (each handler takes its own lock),
        // matching how live commands are drained before tick().
        m_applyingReplay = true;
        for (const auto* e : cmds) {
            if (auto cmd = core::replay::deserializeLogicCommand(e->cmd)) {
                m_router.dispatch(*cmd);
            }
        }
        m_applyingReplay = false;
    }

    void GameLogicManager::updateReplayCheckpoint() {
        // Replay: record a periodic world-hash checkpoint while recording; compare
        // it while playing (logging divergence), and stop when the stream is spent.
        if (m_replayMode == ReplayMode::Off) {
            return;
        }
        const auto t = static_cast<std::uint64_t>(m_world.currentTick());
        if (m_replayMode == ReplayMode::Record) {
            if (t % 30 == 0) {
                m_replay.checkpoint(t, m_world.worldHash());
            }
            return;
        }

        // Play
        if (const auto h = m_replay.hashForTick(t)) {
            const auto actual = m_world.worldHash();
            if (*h != actual && !m_replay.recordedWithCurrentRules()) {
                // 규칙 버전이 다르면 어긋나는 것이 정상이다. 그 경우를 버그로
                // 보고하면 진짜 divergence 가 묻힌다.
                std::cout << "[Replay] tick " << t
                          << " 해시 불일치 (규칙 v" << m_replay.simVersion()
                          << " 로 기록 / 현재 v" << core::sim::kSimVersion
                          << ") - 예상된 차이입니다.\n";
            } else if (*h != actual) {
                std::cerr << "[Replay] divergence at tick " << t
                          << ": expected " << *h
                          << ", actual " << actual
                          << " (check economy, entity HP/action/position, "
                             "unit orders/targets, production/build progress, "
                             "rally points, or projectiles)\n";
            }
        }
        // The last building falls in the last tick, so go on until the viewer has seen it.
        const bool stillFalling = m_world.gameResult() != core::world::GameResult::InProgress &&
            !MatchRules::isResultShown(m_world);
        if (t >= m_replay.lastTick() && !stillFalling && !m_simFrozen) {
            // Freeze on the final frame and keep input locked (mode stays Play,
            // replayActive stays true) so the finished replay never becomes a
            // live, controllable match. The viewer leaves with ESC.
            m_simFrozen = true;
            std::cout << "[Replay] playback finished at tick " << t << " (frozen)\n";
        }
    }
}

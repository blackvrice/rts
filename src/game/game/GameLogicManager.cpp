#include "GameLogicManagerInternal.hpp"

namespace rts::core::manager {
    using namespace glm_detail;
    GameLogicManager::GameLogicManager(
        command::LogicCommandBus &bus,
        command::LogicCommandRouter &router,
        core::world::GameWorld &world)
        : m_world(world), ILogicManager(bus, router) {
        // Populate the initial match state. Extracted into setupInitialWorld so a
        // restart can rebuild the same starting position.
        {
            auto lock = m_world.acquireWriteLock();
            setupInitialWorld(defaultMapPath());
        }

        // If the lobby asked us to play back a specific replay, load it now;
        // otherwise record this live match so it can be reviewed afterwards.
        if (auto replay = core::app::SessionContext::instance().takeReplayToPlay()) {
            startReplayFrom(*replay);
        } else {
            beginRecording();
        }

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
                beginRecording();  // a fresh match records from the start again
            }
        });

        // Select a single entity by handle (multi-selection portrait click).
        m_router.on<command::SelectEntityCommand>([this](const command::SelectEntityCommand &cmd) {
            auto lock = m_world.acquireWriteLock();
            const core::ecs::EntityId id{ cmd.index(), cmd.generation() };
            if (auto element = m_world.resolve(id)) {
                SelectionSystem::SelectedList one;
                one.push_back(element);
                m_selection.replaceSelected(std::move(one));
            }
        });

        // Quick-save / quick-load to a fixed slot (F5 / F9).
        m_router.on<command::SaveGameCommand>([this](const command::SaveGameCommand &) {
            saveGame(quickSavePath());
        });
        m_router.on<command::LoadGameCommand>([this](const command::LoadGameCommand &) {
            loadGame(quickSavePath());
        });

        // Replay record/play (F6 / F7).
        m_router.on<command::ToggleRecordCommand>([this](const command::ToggleRecordCommand &) {
            toggleRecording();
        });
        m_router.on<command::PlayReplayCommand>([this](const command::PlayReplayCommand &) {
            startReplay();
        });

        // Leave the match (ESC): persist the recorded replay, then return to the lobby.
        m_router.on<command::QuitToLobbyCommand>([this](const command::QuitToLobbyCommand &) {
            saveReplayToAppData();
            m_bus.push(std::make_unique<command::SceneChangeCommand>("lobby"));
        });

        m_router.on<command::MoveCommand>([this](const command::MoveCommand &cmd) {
            if (acceptPlayerCommand(cmd)) handleMoveCommand(cmd);
        });

        m_router.on<command::AttackCommand>([this](const command::AttackCommand &cmd) {
            if (acceptPlayerCommand(cmd)) handleAttackCommand(cmd);
        });

        m_router.on<command::AttackMoveCommand>([this](const command::AttackMoveCommand &cmd) {
            if (acceptPlayerCommand(cmd)) handleAttackMoveCommand(cmd);
        });

        m_router.on<command::GatherCommand>([this](const command::GatherCommand &cmd) {
            if (acceptPlayerCommand(cmd)) handleGatherCommand(cmd);
        });

        m_router.on<command::TrainUnitCommand>([this](const command::TrainUnitCommand &cmd) {
            if (acceptPlayerCommand(cmd)) handleTrainCommand(cmd);
        });

        m_router.on<command::CancelProductionCommand>([this](const command::CancelProductionCommand &cmd) {
            if (acceptPlayerCommand(cmd)) handleCancelProduction(cmd);
        });

        m_router.on<command::BuildCommand>([this](const command::BuildCommand &cmd) {
            if (acceptPlayerCommand(cmd)) handleBuildCommand(cmd);
        });

        m_router.on<command::StopCommand>([this](const command::StopCommand &cmd) {
            if (!acceptPlayerCommand(cmd)) return;
            auto lock = m_world.acquireWriteLock();
            if (inputLocked()) return;
            m_movement.cancelQueuedPaths(m_selection.selected());
            for (auto &weak: m_selection.selected()) {
                if (auto element = weak.lock(); element && element->getAction() != model::ActionType::Dead) {
                    if (auto unit = std::dynamic_pointer_cast<model::Unit>(element)) {
                        unit->clearOrderQueue();
                    }
                    element->stop();
                }
            }
        });

        m_router.on<command::HoldPositionCommand>([this](const command::HoldPositionCommand &cmd) {
            if (!acceptPlayerCommand(cmd)) return;
            auto lock = m_world.acquireWriteLock();
            if (inputLocked()) return;
            m_movement.cancelQueuedPaths(m_selection.selected());
            for (auto &weak: m_selection.selected()) {
                if (auto element = weak.lock(); element && element->getAction() != model::ActionType::Dead) {
                    if (auto unit = std::dynamic_pointer_cast<model::Unit>(element)) {
                        unit->clearOrderQueue();
                    }
                    element->holdPosition();
                }
            }
        });

        m_router.on<command::PatrolCommand>([this](const command::PatrolCommand &cmd) {
            if (acceptPlayerCommand(cmd)) handlePatrolCommand(cmd);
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
        if (m_simFrozen) {
            return;
        }
        // Playback: re-dispatch the recorded commands for this tick before the world
        // lock (each handler takes its own lock), matching live-command timing.
        if (m_replayMode == ReplayMode::Play) {
            applyReplayCommands(static_cast<std::uint64_t>(m_world.currentTick()));
        }
        auto lock = m_world.acquireWriteLock();
        m_world.advanceTick();
        world::updateRuntimeServices(m_world, dt);
        m_movement.update(m_world, dt, m_collision);
        world::rebuildSpatialIndex(m_world);
        m_world.updateProjectiles(dt);
        handleAttackRetargets();
        handleAttackMoveOrders();
        handlePatrolOrders();
        handleHoldPositionOrders();
        handleIdleAutoAcquire();
        handleQueuedOrders();
        applyReadyResourceDeliveries();
        handleGatherRedirects();
        flushPendingSpawns();
        recomputeSupply();
        m_world.updateFog();
        captureFeedbackSnapshots();
        // Destroy EntityIds of units/buildings that died this tick so handles to
        // them stop validating (and recycled slots bump generation).
        m_world.pruneDeadEntities();
        updateAI(dt);
        checkVictoryDefeat();

        // Replay: record a periodic world-hash checkpoint while recording; compare
        // it while playing (logging divergence), and stop when the stream is spent.
        if (m_replayMode != ReplayMode::Off) {
            const auto t = static_cast<std::uint64_t>(m_world.currentTick());
            if (m_replayMode == ReplayMode::Record) {
                if (t % 30 == 0) {
                    m_replay.checkpoint(t, m_world.worldHash());
                }
            } else {  // Play
                if (const auto h = m_replay.hashForTick(t)) {
                    if (const auto actual = m_world.worldHash(); *h != actual) {
                        // 규칙 버전이 다르면 어긋나는 것이 정상이다. 그 경우를
                        // 버그로 보고하면 진짜 divergence 가 묻힌다.
                        if (!m_replay.recordedWithCurrentRules()) {
                            std::cout << "[Replay] tick " << t
                                      << " 해시 불일치 (규칙 v" << m_replay.simVersion()
                                      << " 로 기록 / 현재 v" << core::sim::kSimVersion
                                      << ") - 예상된 차이입니다.\n";
                        } else {
                            std::cerr << "[Replay] divergence at tick " << t
                                      << ": expected " << *h
                                      << ", actual " << actual
                                      << " (check economy, entity HP/action/position, "
                                         "unit orders/targets, production/build progress, "
                                         "rally points, or projectiles)\n";
                        }
                    }
                }
                if (t >= m_replay.lastTick() && !m_simFrozen) {
                    // Freeze on the final frame and keep input locked (mode stays Play,
                    // replayActive stays true) so the finished replay never becomes a
                    // live, controllable match. The viewer leaves with ESC.
                    m_simFrozen = true;
                    std::cout << "[Replay] playback finished at tick " << t << " (frozen)\n";
                }
            }
        }
    }

    void GameLogicManager::emitStateFeedback() {
        if (m_aiState == m_lastFeedbackAiState) {
            return;
        }
        m_lastFeedbackAiState = m_aiState;
        if (m_aiState == AiBuildOrderState::Attack) {
            world::emitSound(m_world, world::SoundCue::AttackOrder, aiRallyPoint(), 35.0f);
        }
    }

    void GameLogicManager::captureFeedbackSnapshots() {
        std::unordered_map<std::uint64_t, ElementSnapshot> next;
        for (const auto& element : m_world.getElements()) {
            auto gameElement = std::dynamic_pointer_cast<model::IGameElement>(element);
            if (!gameElement) {
                continue;
            }
            float hp = 0.0f;
            bool complete = false;
            if (const auto unit = std::dynamic_pointer_cast<model::Unit>(element)) {
                hp = unit->getHp();
            } else if (const auto building = std::dynamic_pointer_cast<model::Building>(element)) {
                hp = building->getHp();
                complete = building->isComplete();
            } else if (const auto resource = std::dynamic_pointer_cast<model::ResourceNode>(element)) {
                hp = static_cast<float>(resource->remaining());
            }

            const auto eid = gameElement->entityId();
            const auto id = (static_cast<std::uint64_t>(eid.index) << 32) | eid.generation;
            const auto action = gameElement->getAction();
            if (const auto it = m_feedbackSnapshots.find(id); it != m_feedbackSnapshots.end()) {
                const auto& prev = it->second;
                if (hp < prev.hp && action != model::ActionType::Dead) {
                    world::emitSound(m_world, world::SoundCue::Hit,
                                     gameElement->getPosition(), 44.0f);
                    world::emitEffect(m_world, world::EffectType::HitSpark,
                                      gameElement->getPosition(), 34.0f, 0.28f);
                }
                if (prev.action != model::ActionType::Dead &&
                    action == model::ActionType::Dead) {
                    const auto pos = gameElement->getPosition();
                    world::emitSound(m_world, world::SoundCue::Death, pos, 58.0f);
                    // Brief death puff only; no lingering blood/scorch decal at the spot.
                    world::emitEffect(m_world, world::EffectType::DeathBurst, pos, 52.0f, 0.6f);
                }
                if (!prev.complete && complete) {
                    world::emitSound(m_world, world::SoundCue::ConstructionComplete,
                                     gameElement->getPosition(), 62.0f);
                    world::emitEffect(m_world, world::EffectType::ConstructionDust,
                                      gameElement->getPosition(), 82.0f, 0.75f);
                }
            }
            // Dead elements linger in the world; don't keep tracking them (the
            // death transition already fired) so they can't seed phantom feedback.
            if (action != model::ActionType::Dead) {
                next[id] = ElementSnapshot {
                    .hp = hp,
                    .complete = complete,
                    .action = action
                };
            }
        }
        m_feedbackSnapshots.swap(next);
    }

    bool GameLogicManager::inputLocked() const {
        return m_world.gameResult() != core::world::GameResult::InProgress;
    }
}

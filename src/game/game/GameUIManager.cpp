//
// Created by black on 26. 1. 1..
//

#include "game/game/GameUIManager.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <string_view>
#include <unordered_set>
#include <utility>

#include "core/app/SessionContext.hpp"
#include "core/command/CommandRouterBase.hpp"
#include "core/command/LogicCommand.hpp"
#include "core/command/LogicCommandBus.hpp"
#include "core/command/UICommand.hpp"
#include "core/manager/CameraManager.hpp"
#include "core/model/IElement.hpp"
#include "core/model/IGameElement.hpp"
#include "core/model/PlayerResourceState.hpp"
#include "core/model/PlayerSlot.hpp"
#include "core/model/Unit.hpp"
#include "core/model/Building.hpp"
#include "core/model/ResourceNode.hpp"
#include "core/data/BuildingStaticData.hpp"
#include "core/data/UnitStaticData.hpp"
#include "core/data/DataRegistry.hpp"
#include "core/map/FogOfWar.hpp"
#include "core/render/RenderCommand.hpp"
#include "core/render/RenderQueue.hpp"
#include "core/sim/SimClock.hpp"
#include "core/world/WorldRuntimeServices.hpp"
#include "core/ui/IUIElement.hpp"
#include "core/ui/SelectBox.hpp"
#include "core/ui/TextBox.hpp"
#include "core/model/IViewModel.hpp"
#include "core/viewmodel/ViewSyncContext.hpp"
#include "core/viewmodel/UnitViewModel.hpp"
#include "core/viewmodel/BuildingViewModel.hpp"
#include "core/viewmodel/ResourceNodeViewModel.hpp"
#include "core/viewmodel/ProjectileViewModel.hpp"
#include "core/model/Projectile.hpp"
#include "core/world/GameWorld.hpp"
#include "game/game/CommandTooltip.hpp"
#include "game/game/GameLogicManager.hpp"
#include "game/game/OrderNotice.hpp"
#include "game/game/ResultScreen.hpp"
#include "game/game/systems/AbilitySystem.hpp"
#include "game/game/systems/ConstructionSystem.hpp"
#include "game/game/systems/FusionSystem.hpp"
#include "game/game/systems/GameplayQueries.hpp"
#include "game/game/systems/MatchRules.hpp"
#include "game/game/systems/ProductionSystem.hpp"
#include "game/game/systems/RiftSystem.hpp"

namespace rts::core::manager {
    namespace {
        constexpr float kCameraStep = 128.0f;
        constexpr float kEdgeThreshold = 20.0f;
        constexpr float kEdgeScrollPixelsPerSecond = 480.0f;
        // 멈췄던 프레임(최소화, 창 끌기) 뒤에 카메라가 한 번에 멀리 튀지 않게 하는 상한.
        constexpr float kMaxScrollFrameSeconds = 0.1f;
        constexpr std::chrono::seconds kNoticeDuration { 2 };
        constexpr int kVolumeStep = 10;
        // The most the console covers of the screen (HudOverlay::layout).
        constexpr float kConsoleHeight = 270.0f;

        model::Vector2D mapWorldSize(const world::GameWorld& world) {
            const float tile = std::max(world.gridTransform().tileSize, 1.0f);
            return {
                std::max(1.0f, static_cast<float>(world.gridWidth()) * tile),
                std::max(1.0f, static_cast<float>(world.gridHeight()) * tile)
            };
        }

        const char* stateKey(const core::model::ActionType action) {
            using Action = core::model::ActionType;
            switch (action) {
                case Action::Move:   return "state.move";
                case Action::Attack: return "state.attack";
                case Action::Stop:   return "state.stop";
                case Action::Hold:   return "state.hold";
                case Action::Patrol: return "state.patrol";
                case Action::Gather: return "state.gather";
                case Action::Build:  return "state.build";
                case Action::Train:  return "state.train";
                case Action::Dead:   return "state.dead";
                case Action::Idle:
                case Action::Cast:   break;  // nothing casts yet
            }
            return "state.idle";
        }

        bool usesCommandModifier(const core::model::KeyModifier modifier) {
            using KM = core::model::KeyModifier;
            return static_cast<bool>(modifier & KM::Ctrl) ||
                   static_cast<bool>(modifier & KM::Alt) ||
                   static_cast<bool>(modifier & KM::System);
        }

        bool isShiftKey(const core::model::Key key) {
            return key == core::model::Key::LShift ||
                   key == core::model::Key::RShift;
        }

        bool isControlKey(const core::model::Key key) {
            return key == core::model::Key::LControl ||
                   key == core::model::Key::RControl;
        }

        std::vector<std::weak_ptr<core::model::IGameElement>> selectedOwnUnits(const core::world::GameWorld& world) {
            std::vector<std::weak_ptr<core::model::IGameElement>> own;
            for (const auto& element : world.getElements()) {
                const auto unit = std::dynamic_pointer_cast<core::model::Unit>(element);
                if (unit && unit->state().selected && unit->getTeamId() == world.localPlayerId()) own.push_back(unit);
            }
            return own;
        }

        // What an ability did to the unit, and for how many seconds more.
        std::string effectText(const core::model::Unit::Effect& effect) {
            const int seconds = (effect.ticks + core::sim::kLogicTickHz - 1) / core::sim::kLogicTickHz;
            auto text = core::data::DataRegistry::global().text(effect.shield > 0.0f ? "ability.shield_left" : "ability.time_left");
            core::data::fillIn(text, "{name}", abilityName(effect.ability));
            core::data::fillIn(text, "{seconds}", std::to_string(seconds));
            core::data::fillIn(text, "{shield}", std::to_string(std::lround(effect.shield)));
            return text;
        }

        bool starCraftHotkeyAction(
            const core::model::Key key,
            command::GameplayInputAction& action) {
            using core::model::Key;
            using command::GameplayInputAction;

            switch (key) {
                case Key::M:
                    action = GameplayInputAction::Move;
                    return true;
                case Key::A:
                    // A is attack-move (move to a point, engaging foes en route).
                    // Attacking a specific target is the default right-click.
                    action = GameplayInputAction::AttackMove;
                    return true;
                case Key::S:
                    action = GameplayInputAction::Stop;
                    return true;
                case Key::H:
                    action = GameplayInputAction::HoldPosition;
                    return true;
                case Key::P:
                    action = GameplayInputAction::Patrol;
                    return true;
                case Key::G:
                    action = GameplayInputAction::Gather;
                    return true;
                case Key::B:
                    action = GameplayInputAction::Build;
                    return true;
                case Key::R:
                    action = GameplayInputAction::Repair;
                    return true;
                case Key::T:
                    action = GameplayInputAction::TrainUnit;
                    return true;
                case Key::C:
                    action = GameplayInputAction::CancelProduction;
                    return true;
                default:
                    return false;
            }
        }

        // Particle FX textures are horizontal strips of square frames; frame size
        // equals the sheet height and the count is width/height.
        struct EffectSprite {
            const char* path { "" };
            int frameSize { 0 };
            int frameCount { 0 };
        };

        EffectSprite effectSprite(const core::world::EffectType type) {
            using core::world::EffectType;
            switch (type) {
                case EffectType::AttackFlash:      return { "Particle FX/Fire_01.png", 64, 8 };
                case EffectType::HitSpark:         return { "Particle FX/Explosion_01.png", 192, 8 };
                case EffectType::DeathBurst:       return { "Particle FX/Dust_02.png", 64, 10 };
                case EffectType::Explosion:        return { "Particle FX/Explosion_02.png", 192, 10 };
                case EffectType::ConstructionDust: return { "Particle FX/Dust_01.png", 64, 8 };
                case EffectType::ResourceGather:   return { "Particle FX/Dust_02.png", 64, 10 };
                case EffectType::Heal:             return { "Units/Blue Units/Monk/Heal_Effect.png", 192, 11 };
                case EffectType::ScorchDecal:
                case EffectType::AbilityRing:
                case EffectType::BloodDecal:
                    return {};
            }
            return {};
        }

        // 명령 아이콘 키도 문자열 id 에서 나온다. enum switch 두 개가 있던 자리다.
        // 아이콘이 없는 타입은 렌더러가 기본 아이콘으로 떨어뜨린다.
        std::string trainCommandIconKey(const core::type::TypeId unit) {
            return "command.train." + std::string { unit.str() };
        }

        std::string buildCommandIconKey(const core::type::TypeId building) {
            return "command.build." + std::string { building.str() };
        }

        // What the buildings train, those that are under way first and then place by place.
        void fillTrainQueue(core::render::UpdateHudSelection& selection, const core::world::GameWorld& world,
                            const std::vector<std::shared_ptr<core::model::Building>>& producers) {
            for (int place = 0; place < core::model::Building::kMaxTrainQueue; ++place) {
                for (const auto& producer : producers) {
                    if (place >= producer->trainQueueSize()) continue;
                    const auto type = producer->trainQueueAt(place);
                    selection.trainQueue.push_back(
                        { unitName(type), trainCommandIconKey(type), place == 0 ? producer->trainProgress() : 0.0f });
                }
            }
            selection.trainQueueCapacity = core::model::Building::kMaxTrainQueue *
                static_cast<int>(std::ranges::count_if(producers, &core::model::Building::isComplete));
            // Those that are becoming another kind there, the ones nearest to it first.
            for (const auto& producer : producers) {
                for (const auto& trainee : queries::conversionsAt(world, *producer)) {
                    const auto& conversion = *trainee->conversion();
                    const float progress = trainee->isRestoring()
                        ? trainee->getHp() / trainee->getMaxHp()
                        : conversion.progress / std::max(queries::conversionSeconds(conversion.target), 0.1f);
                    selection.trainQueue.push_back(
                        { unitName(conversion.target), trainCommandIconKey(conversion.target), progress });
                }
            }
            selection.trainQueueCount = static_cast<int>(selection.trainQueue.size());
            selection.trainProgress01 = selection.trainQueue.empty() ? 0.0f : selection.trainQueue.front().progress01;
        }

        // About as wide as ten soldiers standing together.
        constexpr float kRiftRadius = 72.0f;

        // Caller holds a lock.
        std::vector<std::shared_ptr<core::model::Building>> selectedGates(const core::world::GameWorld& world) {
            std::vector<std::shared_ptr<core::model::Building>> gates;
            for (const auto& element : world.getElements()) {
                auto building = std::dynamic_pointer_cast<core::model::Building>(element);
                if (building && building->state().selected && building->getTeamId() == world.localPlayerId() &&
                    building->getAction() != core::model::ActionType::Dead &&
                    core::data::DataRegistry::global().buildingOrDefault(building->typeId()).descent.any()) {
                    gates.push_back(std::move(building));
                }
            }
            return gates;
        }

        // What a throne or a gate is doing with the pacts of its player, and who waits.
        std::string pactsText(const core::world::Pacts& pacts, const core::model::Building& building, std::string state) {
            const auto& registry = core::data::DataRegistry::global();
            const auto withSeconds = [&](const char* key, const int ticks) {
                auto text = registry.text(key);
                core::data::fillIn(text, "{state}", state);
                core::data::fillIn(text, "{seconds}", std::to_string((ticks + core::sim::kLogicTickHz - 1) / core::sim::kLogicTickHz));
                state = std::move(text);
            };
            if (registry.buildingOrDefault(building.typeId()).descent.any()) {
                if (!pacts.coming.empty() && pacts.gate == building.entityId()) withSeconds("state.gate_opens", pacts.omenTicks);
                else if (pacts.gateRest > 0) withSeconds("state.gate_rests", pacts.gateRest);
            }
            std::vector<std::pair<core::type::TypeId, int>> kinds;
            for (const auto kind : pacts.waiting) {
                const auto known = std::ranges::find(kinds, kind, &std::pair<core::type::TypeId, int>::first);
                if (known == kinds.end()) kinds.emplace_back(kind, 1);
                else ++known->second;
            }
            std::string names;
            for (const auto& [kind, count] : kinds) {
                names += (names.empty() ? "" : ", ") + unitName(kind) + (count > 1 ? " " + std::to_string(count) : "");
            }
            auto text = registry.text(kinds.empty() ? "state.no_pacts" : "state.pacts");
            core::data::fillIn(text, "{state}", state);
            core::data::fillIn(text, "{count}", std::to_string(pacts.waiting.size()));
            core::data::fillIn(text, "{names}", names);
            return text;
        }

        // The picture is "world.remains" in data/animations.json; without one a few bones are drawn.
        void emitRemains(core::render::RenderQueue& queue, const core::world::Remains& one) {
            constexpr int kBelowUnits = -4;
            const auto [x, y] = one.position;
            if (const auto* clip = core::data::DataRegistry::global().sprite("world.remains")) {
                queue.emplace(core::render::RenderLayer::World, kBelowUnits, core::render::DrawSprite {
                    .x = x - clip->anchorX, .y = y - clip->anchorY, .w = clip->displayW, .h = clip->displayH,
                    .texturePath = clip->texture,
                    .sourceX = clip->sourceX, .sourceY = clip->sourceY, .sourceW = clip->sourceW, .sourceH = clip->sourceH,
                    .frameCount = clip->frameCount, .framesPerSecond = clip->fps, .trimTransparent = clip->trim });
                return;
            }
            const float left = static_cast<float>(one.ticksLeft) / static_cast<float>(3 * core::sim::kLogicTickHz);
            const auto alpha = static_cast<std::uint32_t>(std::clamp(left, 0.0f, 1.0f) * 230.0f) << 24;
            const auto spot = [&](const float dx, const float dy, const float radius, const std::uint32_t rgb) {
                queue.emplace(core::render::RenderLayer::World, kBelowUnits, core::render::DrawCircle {
                    .cx = x + dx, .cy = y + dy, .radius = radius, .border_color = 0u, .color = alpha | rgb });
            };
            spot(0.0f, 2.0f, 17.0f, 0x2A1A22u);
            for (const auto& [dx, dy] : { std::pair { -12.0f, 6.0f }, { -6.0f, 9.0f }, { 1.0f, 11.0f }, { 8.0f, 9.0f }, { 12.0f, 4.0f } }) {
                spot(dx, dy, 3.0f, 0xD9D2BCu);
            }
            spot(0.0f, -3.0f, 8.0f, 0xEDE7D3u);
            spot(-3.0f, -3.0f, 2.0f, 0x2A1A22u);
            spot(3.0f, -3.0f, 2.0f, 0x2A1A22u);
        }

        void emitRuntimeEffect(core::render::RenderQueue& queue,
                               const core::world::ActiveEffect& effect) {
            if (effect.age < 0.0f) return;
            const float duration = effect.duration > 0.0f ? effect.duration : 0.1f;
            const float fade = std::clamp(1.0f - effect.age / duration, 0.0f, 1.0f);
            const auto alpha = static_cast<std::uint32_t>(fade * 255.0f);
            if (effect.type == core::world::EffectType::ScorchDecal ||
                effect.type == core::world::EffectType::BloodDecal) {
                // A circle has its alpha in front.
                const std::uint32_t color = (effect.color >> 8) | (std::min(alpha, effect.color & 0xFFu) << 24);
                queue.emplace(
                    core::render::RenderLayer::World,
                    -5,
                    core::render::DrawCircle {
                        .cx = effect.position.x,
                        .cy = effect.position.y,
                        .radius = effect.radius,
                        .border_color = 0x00000000u,
                        .color = color
                    });
                return;
            }

            if (effect.type == core::world::EffectType::AbilityRing) {
                // It runs out from the middle and stays at its edge while it pales.
                const float reach = std::min(1.0f, 2.5f * effect.age / duration);
                const std::uint32_t rgb = effect.color >> 8;
                queue.emplace(core::render::RenderLayer::World, -3, core::render::DrawCircle {
                    .cx = effect.position.x, .cy = effect.position.y, .radius = std::max(6.0f, effect.radius * reach),
                    .border_color = rgb | (alpha << 24), .color = rgb | ((alpha / 3) << 24) });
                return;
            }

            const EffectSprite es = effectSprite(effect.type);
            if (!es.path || es.path[0] == '\0' || es.frameSize <= 0) {
                return;
            }
            // Pick a single frame from the strip based on how far the effect has
            // played, so one frame fills the box instead of the whole sheet.
            const float progress = std::clamp(effect.age / duration, 0.0f, 1.0f);
            const int frameIndex = es.frameCount > 0
                ? std::min(static_cast<int>(progress * es.frameCount), es.frameCount - 1)
                : 0;
            const float size = effect.radius * (1.0f + (effect.age / duration) * 0.35f);
            // Blows and shots are at the height of the chest; dust and blasts stay on the ground.
            const bool raised = effect.type == core::world::EffectType::AttackFlash ||
                effect.type == core::world::EffectType::HitSpark ||
                effect.type == core::world::EffectType::Heal;
            const float centerY = effect.position.y -
                (raised ? core::viewmodel::ProjectileViewModel::kFlightHeight : 0.0f);
            queue.emplace(
                core::render::RenderLayer::World,
                85,
                core::render::DrawSprite {
                    .x = effect.position.x - size,
                    .y = centerY - size,
                    .w = size * 2.0f,
                    .h = size * 2.0f,
                    .texturePath = es.path,
                    .sourceX = frameIndex * es.frameSize,
                    .sourceY = 0,
                    .sourceW = es.frameSize,
                    .sourceH = es.frameSize,
                    .frameCount = 1,
                    .framesPerSecond = 0.0f,
                    .trimTransparent = false,
                    .rotation = effect.rotation
                });
        }
    }

    GameUIManager::~GameUIManager() = default;

    GameUIManager::GameUIManager(command::UICommandRouter &router, command::LogicCommandBus &logicBus,
                                 core::render::RenderQueue &render_queue, world::GameWorld& world,
                                 CameraManager& camera) : m_world(world), m_camera(camera), IUIManager(
        router, logicBus, render_queue) {

        router.on<command::MouseLeftPressedCommand>(
            [this](const command::MouseLeftPressedCommand &cmd) {
                const core::model::Vector2D &pos = cmd.position();
                if (m_menu.isOpen()) {
                    if (const auto choice = m_menu.choiceAt(pos, menuMatch(), m_camera.viewportSize())) {
                        choose(*choice);
                    }
                    return;
                }
                if (m_world.isReplayActive() || isPaused()) return;  // only to look at
                m_isDragging = true;

                // Ctrl-click or a quick double-click on the same spot arms
                // "select all of this type" for the release that follows.
                const auto now = std::chrono::steady_clock::now();
                const bool quick = (now - m_lastClickTime) < std::chrono::milliseconds(350);
                const bool nearLast = pos.distanceTo(m_lastClickPos) < 16.0f;
                m_selectSameType = m_ctrl || (quick && nearLast);
                m_lastClickTime = now;
                m_lastClickPos = pos;

                for (const auto &element: m_elements) {
                    element->MouseDown(pos);
                }
            }
        );
        router.on<command::MouseMoveCommand>(
            [this](const command::MouseMoveCommand &cmd) {
                const core::model::Vector2D &pos = cmd.position();
                m_cursor = pos;
                if (cmd.isOverHud()) return;
                m_mousePos = pos;
                m_hasMousePos = true;
                for (const auto &element: m_elements) {
                    element->MouseMove(pos);
                }
            }
        );
        router.on<command::MouseLeftReleasedCommand>(
            [this](const command::MouseLeftReleasedCommand &cmd) {
                if (m_world.isReplayActive()) return;  // viewer-only during playback
                m_isDragging = false;
                const core::model::Vector2D &pos = cmd.position();
                for (const auto &element: m_elements) {
                    element->MouseUp(pos);
                }
            }
        );

        router.on<command::MouseRightPressedCommand>(
            [this](const command::MouseRightPressedCommand &cmd) {
                issueWorldOrder(cmd.position());
            }
        );

        router.on<command::MinimapCommand>(
            [this](const command::MinimapCommand &cmd) {
                const auto worldSize = mapWorldSize(m_world);
                const float worldW = worldSize.x;
                const float worldH = worldSize.y;
                if (worldW <= 0.0f || worldH <= 0.0f) return;
                const core::model::Vector2D world{ cmd.u() * worldW, cmd.v() * worldH };
                if (cmd.isRight()) {
                    // Right-click on the minimap issues a world order at that point.
                    issueWorldOrderAtWorld(world);
                } else {
                    centerCameraOn(world);
                }
            }
        );

        router.on<command::BuildMenuSelectCommand>(
            [this](const command::BuildMenuSelectCommand &cmd) {
                if (!canOrder()) return;
                // After a refusal the submenu stays open to choose something else.
                m_buildMenuOpen = !armBuildPlacement(cmd.building());
            }
        );

        router.on<command::ShowBuildMenuCommand>(
            [this](const command::ShowBuildMenuCommand &cmd) {
                if (isPaused()) return;
                m_buildMenuOpen = cmd.open();
                m_buildMenuResearch = cmd.research();
            }
        );

        router.on<command::TrainMenuSelectCommand>(
            [this](const command::TrainMenuSelectCommand &cmd) {
                if (!canOrder()) return;
                // Train the unit chosen from the production building's list (current
                // selection resolves the building; the logic validates cost/tech).
                m_logicBus.push(std::make_unique<command::TrainUnitCommand>(-1, cmd.unit()));
            }
        );

        router.on<command::FuseMenuSelectCommand>(
            [this](const command::FuseMenuSelectCommand &cmd) {
                if (!canOrder()) return;
                m_logicBus.push(std::make_unique<command::FuseCommand>(cmd.kind()));
            }
        );

        router.on<command::AbilitySelectCommand>(
            [this](const command::AbilitySelectCommand &cmd) {
                if (!canOrder()) return;
                if (!cmd.toggles()) {
                    chooseAbility(cmd.ability());
                    return;
                }
                const auto shown = std::ranges::find(m_shownAbilities, cmd.ability(),
                                                     &std::pair<core::type::TypeId, bool>::first);
                if (shown != m_shownAbilities.end()) {
                    m_logicBus.push(std::make_unique<command::LeaveAbilityCommand>(cmd.ability(), !shown->second));
                }
            }
        );

        router.on<command::SelectEntityUICommand>(
            [this](const command::SelectEntityUICommand &cmd) {
                if (m_world.isReplayActive() || isPaused()) return;  // only to look at
                // Clicking a portrait in the multi-selection list selects only that unit.
                m_logicBus.push(std::make_unique<command::SelectEntityCommand>(
                    cmd.index(), cmd.generation()));
            }
        );

        router.on<command::SelectIdleWorkerCommand>(
            [this](const command::SelectIdleWorkerCommand &) {
                selectNextIdleWorker();
            }
        );

        router.on<command::GameplayInputCommand>(
            [this](const command::GameplayInputCommand &cmd) {
                handleGameplayInput(cmd);
            }
        );

        router.on<command::KeyPressedCommand>(
            [this](const command::KeyPressedCommand &cmd) {
                handleKeyPressed(cmd);
            }
        );

        router.on<command::KeyReleasedCommand>([this](const command::KeyReleasedCommand &cmd) {
            const core::model::Key &key = cmd.getCode();
            using KM = core::model::KeyModifier;
            const KM &modifier = cmd.getMods();
            if (isControlKey(key)) {
                m_ctrl = static_cast<bool>(modifier & KM::Ctrl);
            } else if (!static_cast<bool>(modifier & KM::Ctrl)) {
                m_ctrl = false;
            }
            if (isShiftKey(key)) {
                m_shift = static_cast<bool>(modifier & KM::Shift);
            } else if (!static_cast<bool>(modifier & KM::Shift)) {
                m_shift = false;
            }
        });
        m_elements.push_back(std::make_unique<core::ui::SelectBox>(
            logicBus, m_camera, m_shift, m_selectSameType));
    }

    bool GameUIManager::canOrder() const {
        return m_world.gameResult() == core::world::GameResult::InProgress &&
               !m_world.isReplayActive() && !isPaused();
    }

    GameMenu::Match GameUIManager::menuMatch() const {
        if (m_world.isReplayActive()) return GameMenu::Match::Replay;
        return m_world.gameResult() == core::world::GameResult::InProgress
            ? GameMenu::Match::Playing : GameMenu::Match::Decided;
    }

    void GameUIManager::syncPause() {
        if (isPaused() == m_pauseSent) {
            return;
        }
        m_pauseSent = isPaused();
        if (m_pauseSent) {
            m_logicBus.push(std::make_unique<command::PauseGameCommand>());
        } else {
            m_logicBus.push(std::make_unique<command::ResumeGameCommand>());
        }
    }

    void GameUIManager::endPause() {
        m_menu.close();
        m_pausedByKey = false;
        syncPause();
    }

    void GameUIManager::handleKeyPressed(const command::KeyPressedCommand& cmd) {
        using core::model::Key;
        using KM = core::model::KeyModifier;
        const Key key = cmd.getCode();
        const KM modifier = cmd.getMods();
        if (isControlKey(key) || static_cast<bool>(modifier & KM::Ctrl)) m_ctrl = true;
        if (isShiftKey(key) || static_cast<bool>(modifier & KM::Shift)) m_shift = true;

        // A key held down must not open and close the menu over and over.
        if (key == Key::Escape) {
            if (!cmd.isRepeated()) handleEscape();
            return;
        }
        if (m_menu.isOpen() || handleViewKey(key)) {
            return;
        }

        // Result screen: Enter restarts the match; the rest is in the menu. Not before it is on
        // the screen, or a key meant for the battle ends it all.
        if (!m_world.isReplayActive() && m_world.gameResult() != core::world::GameResult::InProgress) {
            if (key == Key::Enter && MatchRules::isResultShown(m_world)) {
                m_logicBus.push(std::make_unique<command::RestartCommand>());
            }
            return;
        }
        if (key == Key::Pause) {
            if (!cmd.isRepeated()) {
                m_pausedByKey = !m_pausedByKey;
                syncPause();
            }
            return;
        }
        if (m_world.isReplayActive()) {
            return;  // there is nothing to do but watch
        }
        if (key == Key::F5) {
            m_logicBus.push(std::make_unique<command::SaveGameCommand>());
            return;
        }
        if (key == Key::F9) {
            m_logicBus.push(std::make_unique<command::LoadGameCommand>());
            return;
        }
        if (isPaused()) {
            return;
        }

        if (!usesCommandModifier(modifier) && key >= Key::A && key <= Key::Z) {
            const std::string letter(1, static_cast<char>('A' + (static_cast<int>(key) - static_cast<int>(Key::A))));
            for (const auto& [ability, runsItself] : m_shownAbilities) {
                const auto* data = core::data::DataRegistry::global().ability(ability);
                if (data && data->hotkey == letter) {
                    if (!cmd.isRepeated()) chooseAbility(ability);
                    return;
                }
            }
        }

        command::GameplayInputAction hotkeyAction {};
        // StarCraft-style command hotkeys mirror the HUD command buttons
        // so both input paths stay aligned with the same LogicCommand bridge.
        if (!usesCommandModifier(modifier) && starCraftHotkeyAction(key, hotkeyAction)) {
            handleGameplayInput(command::GameplayInputCommand(hotkeyAction));
            return;
        }

        switch (key) {
            case Key::F1:
                if (!cmd.isRepeated()) selectNextIdleWorker();
                break;
            case Key::F2:
                if (!cmd.isRepeated()) m_logicBus.push(std::make_unique<command::SelectArmyCommand>());
                break;
            case Key::F6:
                // Toggle replay recording (writes the log on stop).
                m_logicBus.push(std::make_unique<command::ToggleRecordCommand>());
                break;
            case Key::F7:
                // Replay the saved command log from the start.
                m_logicBus.push(std::make_unique<command::PlayReplayCommand>());
                break;
            case core::model::Key::Num1:
            case core::model::Key::Num2:
            case core::model::Key::Num3:
            case core::model::Key::Num4:
            case core::model::Key::Num5:
            case core::model::Key::Num6:
            case core::model::Key::Num7:
            case core::model::Key::Num8:
            case core::model::Key::Num9:
            case core::model::Key::Num0:
            {

                uint16_t num = static_cast<uint16_t>(key - core::model::Key::Num1);
                if (static_cast<bool>(modifier & KM::Ctrl) && static_cast<bool>(modifier & KM::Shift)) {
                }
                else if (static_cast<bool>(modifier & KM::Ctrl)) {
                    m_logicBus.push(std::make_unique<command::ControlGroupAssignCommand>(num));
                }
                else if (static_cast<bool>(modifier & KM::Shift)) {
                    m_logicBus.push(std::make_unique<command::ControlGroupAddCommand>(num));
                }
                else {
                    m_logicBus.push(std::make_unique<command::ControlGroupSelectCommand>(num));
                }
                break;
            }
            default:
                break;
        }
    }

    bool GameUIManager::handleViewKey(const core::model::Key key) {
        switch (key) {
            case core::model::Key::Left:  m_camera.moveBy({-kCameraStep, 0.0f}); return true;
            case core::model::Key::Right: m_camera.moveBy({ kCameraStep, 0.0f}); return true;
            case core::model::Key::Up:    m_camera.moveBy({0.0f, -kCameraStep}); return true;
            case core::model::Key::Down:  m_camera.moveBy({0.0f,  kCameraStep}); return true;
            case core::model::Key::Space:
                if (const auto& place = m_attackAlerts.lastPlace()) centerCameraOn(*place);
                return true;
            case core::model::Key::Subtract:
            case core::model::Key::Hyphen:
                changeSpeed(core::sim::slowerThan(m_speedPercent));
                return true;
            case core::model::Key::Add:
            case core::model::Key::Equal:  // the key with the plus
                changeSpeed(core::sim::fasterThan(m_speedPercent));
                return true;
            case core::model::Key::F3:
                // Toggle the deterministic debug overlay (tick + world hash).
                m_showDebugOverlay = !m_showDebugOverlay;
                return true;
            default:
                return false;
        }
    }

    void GameUIManager::selectNextIdleWorker() {
        if (!canOrder()) return;
        core::model::Vector2D position;
        {
            const auto lock = m_world.acquireReadLock();
            const auto idle = queries::idleWorkers(m_world, m_world.localPlayerId());
            if (idle.empty()) return;
            // On from the last one, which may have work by now or be gone.
            auto next = std::ranges::find_if(idle, [this](const auto& worker) {
                return m_lastIdleWorker && worker->entityId().index > *m_lastIdleWorker;
            });
            if (next == idle.end()) next = idle.begin();
            const auto id = (*next)->entityId();
            m_lastIdleWorker = id.index;
            m_logicBus.push(std::make_unique<command::SelectEntityCommand>(id.index, id.generation));
            position = (*next)->getPosition();
        }
        if (!isInView(position)) centerCameraOn(position);
    }

    void GameUIManager::handleEscape() {
        if (m_menu.isOpen()) {
            m_menu.back();
        } else if (canOrder() && m_worldOrderMode != WorldOrderMode::Attack) {
            m_worldOrderMode = WorldOrderMode::Attack;
        } else if (canOrder() && m_buildMenuOpen) {
            m_buildMenuOpen = false;
        } else {
            m_menu.open();
        }
        syncPause();
    }

    void GameUIManager::choose(const GameMenu::Choice choice) {
        using Choice = GameMenu::Choice;
        switch (choice) {
            case Choice::Continue:
                endPause();
                break;
            case Choice::Save:
                m_logicBus.push(std::make_unique<command::SaveGameCommand>());
                break;
            case Choice::Load:
                // The menu stays until the save is loaded (renderNotice), in case it cannot be.
                m_logicBus.push(std::make_unique<command::LoadGameCommand>());
                break;
            case Choice::Settings:
                m_menu.openSettings();
                break;
            case Choice::Surrender:
                m_menu.askToSurrender();
                break;
            case Choice::ConfirmSurrender:
                endPause();  // first, since a paused match takes no orders
                m_logicBus.push(std::make_unique<command::SurrenderCommand>());
                break;
            case Choice::Restart:
                endPause();
                m_logicBus.push(std::make_unique<command::RestartCommand>());
                break;
            case Choice::Leave:
                m_logicBus.push(std::make_unique<command::QuitToLobbyCommand>());
                break;
            case Choice::VolumeDown:
                changeVolume(-kVolumeStep);
                break;
            case Choice::VolumeUp:
                changeVolume(kVolumeStep);
                break;
            case Choice::Slower:
                changeSpeed(core::sim::slowerThan(m_speedPercent));
                break;
            case Choice::Faster:
                changeSpeed(core::sim::fasterThan(m_speedPercent));
                break;
            case Choice::Back:
                m_menu.back();
                break;
        }
    }

    void GameUIManager::changeVolume(const int by) {
        auto& session = core::app::SessionContext::instance();
        auto settings = session.settings();
        settings.volume = std::clamp(settings.volume + by, 0, core::app::UserSettings::kMaxVolume);
        session.changeSettings(settings);
        m_volumeChanged = true;
    }

    void GameUIManager::changeSpeed(const int percent) {
        m_speedPercent = percent;
        // Units glide from tick to tick; measuring the new length first would make them stutter.
        m_measuredTickSeconds = std::chrono::duration<float>(core::sim::tickInterval(percent)).count();
        m_logicBus.push(std::make_unique<command::SetGameSpeedCommand>(percent));
    }

    void GameUIManager::issueWorldOrder(const core::model::Vector2D& screenPosition) {
        issueWorldOrderAtWorld(m_camera.screenToWorld(screenPosition));
    }

    void GameUIManager::issueWorldOrderAtWorld(const core::model::Vector2D& worldPos) {
        if (!canOrder()) {
            return;
        }

        switch (m_worldOrderMode) {
            case WorldOrderMode::Move:
                m_logicBus.push(std::make_unique<command::MoveCommand>(worldPos, m_shift));
                break;
            case WorldOrderMode::Attack: {
                // Name the element under the cursor by EntityId so the command
                // targets that exact entity; the logic still validates it and
                // falls back to positional resolution when needed.
                core::ecs::EntityId targetId = core::ecs::InvalidEntityId;
                {
                    const auto lock = m_world.acquireReadLock();
                    if (const auto clicked = core::manager::queries::clickedElement(m_world, worldPos)) {
                        targetId = clicked->entityId();
                    }
                }
                m_logicBus.push(std::make_unique<command::AttackCommand>(worldPos, m_shift, targetId));
                break;
            }
            case WorldOrderMode::AttackMove:
                m_logicBus.push(std::make_unique<command::AttackMoveCommand>(-1, worldPos));
                break;
            case WorldOrderMode::Patrol:
                m_logicBus.push(std::make_unique<command::PatrolCommand>(
                    -1, core::model::Vector2D{}, worldPos));
                break;
            case WorldOrderMode::Gather:
                m_logicBus.push(std::make_unique<command::GatherCommand>(worldPos));
                break;
            case WorldOrderMode::Build:
                // Place the building the player armed from the build submenu.
                m_logicBus.push(std::make_unique<command::BuildCommand>(m_pendingBuilding, worldPos));
                break;
            case WorldOrderMode::Repair:
                m_logicBus.push(std::make_unique<command::RepairCommand>(worldPos, m_shift));
                break;
            case WorldOrderMode::Descend:
                m_logicBus.push(std::make_unique<command::DescendCommand>(worldPos));
                break;
            case WorldOrderMode::Ability:
                m_logicBus.push(std::make_unique<command::UseAbilityCommand>(m_pendingAbility, worldPos));
                break;
        }

        m_worldOrderMode = WorldOrderMode::Attack;
    }

    void GameUIManager::chooseAbility(const core::type::TypeId ability) {
        const auto* data = core::data::DataRegistry::global().ability(ability);
        if (!data || !canOrder()) return;
        core::world::OrderRefusal refusal;
        core::model::Vector2D place;
        {
            const auto lock = m_world.acquireReadLock();
            const auto own = selectedOwnUnits(m_world);
            const auto caster = std::ranges::find_if(own, [ability](const auto& weak) {
                const auto unit = std::dynamic_pointer_cast<core::model::Unit>(weak.lock());
                return unit && unit->abilityId() == ability;
            });
            if (caster == own.end()) return;
            place = caster->lock()->getPosition();
            refusal = AbilitySystem::castersRefusal(own, ability);
        }
        if (refusal.refused()) {
            showNotice(refusalText(refusal), true);
        } else if (data->target == core::data::AbilityTarget::Self) {
            m_logicBus.push(std::make_unique<command::UseAbilityCommand>(ability, place));
        } else {
            // The next right-click chooses the target.
            m_pendingAbility = ability;
            m_worldOrderMode = WorldOrderMode::Ability;
        }
    }

    void GameUIManager::renderAbilityAim() {
        if (m_worldOrderMode != WorldOrderMode::Ability || !m_hasMousePos) return;
        const auto* data = core::data::DataRegistry::global().ability(m_pendingAbility);
        const auto worldPos = m_camera.screenToWorld(m_mousePos);
        bool possible = false, hasCaster = false;
        for (const auto& weak : selectedOwnUnits(m_world)) {
            const auto unit = std::dynamic_pointer_cast<core::model::Unit>(weak.lock());
            if (!data || !unit || unit->abilityId() != m_pendingAbility) continue;
            hasCaster = true;
            const auto [x, y] = unit->getPosition();
            m_renderQueue.emplace(core::render::RenderLayer::World, -3, core::render::DrawCircle {
                .cx = x, .cy = y, .radius = data->reach, .border_color = (data->color & 0x00FFFFFFu) | 0xC0000000u, .color = 0u });
            possible = possible || !AbilitySystem::refusalAt(m_world, *unit, worldPos).refused();
        }
        if (!hasCaster) {
            m_worldOrderMode = WorldOrderMode::Attack;
            return;
        }
        // One that is for a single unit gets a small circle around the cursor.
        m_renderQueue.emplace(core::render::RenderLayer::World, 50, core::render::DrawCircle {
            .cx = worldPos.x, .cy = worldPos.y, .radius = data->radius > 0.0f ? data->radius : 18.0f,
            .border_color = possible ? 0xFF44EE44u : 0xFFEE2222u, .color = possible ? 0x3044EE44u : 0x30EE2222u });
    }

    core::type::TypeId GameUIManager::hotkeyBuilding() const {
        const auto& buildings = queries::raceOf(m_world, m_world.localPlayerId()).buildings;
        // A loaded match may be one of another race.
        if (std::ranges::find(buildings, m_pendingBuilding) != buildings.end()) {
            return m_pendingBuilding;
        }
        const auto& registry = core::data::DataRegistry::global();
        const auto army = std::ranges::find_if(buildings, [&registry](const core::type::TypeId id) {
            return registry.producesArmy(registry.buildingOrDefault(id));
        });
        return army != buildings.end() ? *army : buildings.front();
    }

    bool GameUIManager::armBuildPlacement(const core::type::TypeId building) {
        core::world::OrderRefusal refusal;
        {
            const auto lock = m_world.acquireReadLock();
            if (!queries::selectedBuilder(m_world, m_world.localPlayerId())) {
                return false;  // the hotkey without a worker
            }
            refusal = queries::buildRefusal(m_world, m_world.localPlayerId(), building);
        }
        if (refusal.refused()) {
            showNotice(refusalText(refusal), true);
            return false;
        }
        // The next right-click chooses the site.
        m_pendingBuilding = building;
        m_worldOrderMode = WorldOrderMode::Build;
        return true;
    }

    void GameUIManager::showNotice(std::string text, const bool problem) {
        m_notice = std::move(text);
        m_noticeUntil = std::chrono::steady_clock::now() + kNoticeDuration;
        m_noticeSoundPending = problem;
    }

    void GameUIManager::renderNotice() {
        for (const auto& event : core::world::refusalEvents(m_world)) {
            if (event.serial <= m_lastRefusalSerial) {
                continue;
            }
            m_lastRefusalSerial = event.serial;
            if (event.playerId == m_world.localPlayerId()) {
                showNotice(refusalText(event.refusal), true);
            }
        }
        for (const auto& event : core::world::saveEvents(m_world)) {
            if (event.serial <= m_lastSaveSerial) {
                continue;
            }
            m_lastSaveSerial = event.serial;
            const bool done = event.notice == core::world::SaveNotice::Saved ||
                              event.notice == core::world::SaveNotice::Loaded;
            showNotice(saveText(event.notice), !done);
            if (event.notice == core::world::SaveNotice::Loaded) {
                m_worldOrderMode = WorldOrderMode::Attack;  // it was armed in another match
                m_attackAlerts.clear();
                endPause();
            }
        }
        if (m_noticeSoundPending) {
            m_noticeSoundPending = false;
            m_renderQueue.emplace(
                core::render::RenderLayer::UI,
                -96,
                core::render::PlaySound {
                    .cue = core::world::soundCueKey(core::world::SoundCue::ResourceShortage),
                    .volume = 70.0f
                });
        }
        if (std::chrono::steady_clock::now() < m_noticeUntil) {
            m_renderQueue.emplace(
                core::render::RenderLayer::UI, -95, core::render::UpdateHudNotice { m_notice });
        }
    }

    void GameUIManager::renderAttackAlarm() {
        const auto now = m_world.currentTick();
        if (now < m_attackTick) {
            m_attackAlerts.clear();  // the match began anew or went back to a save
        }
        m_attackTick = now;
        for (const auto& event : core::world::attackEvents(m_world)) {
            if (event.serial <= m_lastAttackSerial) {
                continue;
            }
            m_lastAttackSerial = event.serial;
            if (event.playerId != m_world.localPlayerId() ||
                m_world.gameResult() != core::world::GameResult::InProgress ||
                !m_attackAlerts.hit(event.position, now, isInView(event.position))) {
                continue;
            }
            showNotice(core::data::DataRegistry::global().text(
                event.building ? "alert.building" : "alert.unit"), false);
            m_renderQueue.emplace(core::render::RenderLayer::UI, -96, core::render::PlaySound {
                .cue = core::world::soundCueKey(core::world::SoundCue::UnderAttack),
                .volume = 80.0f
            });
        }
    }

    std::vector<GameUIManager::ShownRally> GameUIManager::shownRallies() const {
        std::vector<ShownRally> rallies;
        for (const auto& element : m_world.getElements()) {
            // Other players' buildings can be selected too, but their plans are not shown.
            const auto building = std::dynamic_pointer_cast<core::model::Building>(element);
            if (building && building->state().selected && building->rally() &&
                building->getTeamId() == m_world.localPlayerId() &&
                building->getAction() != core::model::ActionType::Dead) {
                rallies.push_back({ .from = building->getPosition(), .to = building->rally()->point });
            }
        }
        return rallies;
    }

    bool GameUIManager::isInView(const core::model::Vector2D& worldPos) const {
        const auto screen = m_camera.worldToScreen(worldPos);
        const auto& vp = m_camera.viewportSize();
        return screen.x >= 0.0f && screen.x <= vp.x && screen.y >= 0.0f && screen.y <= vp.y - kConsoleHeight;
    }

    void GameUIManager::centerCameraOn(const core::model::Vector2D& worldPos) {
        const auto& vp = m_camera.viewportSize();
        m_camera.setPosition({ worldPos.x - vp.x * 0.5f, worldPos.y - vp.y * 0.5f });
    }

    void GameUIManager::renderSpeed() {
        m_renderQueue.emplace(core::render::RenderLayer::UI, -96, core::render::SetAnimationSpeed {
            static_cast<float>(m_speedPercent) / core::sim::kNormalSpeed });
        if (m_speedPercent == core::sim::kNormalSpeed) {
            return;
        }
        // Under the debug line, which has the corner.
        m_renderQueue.emplace(core::render::RenderLayer::UI, -61, core::render::DrawRect {
            .rect = { { 12.0f, 40.0f }, { 152.0f, 68.0f } }, .border_color = 0x467E8AD2u, .color = 0x081016E8u });
        m_renderQueue.emplace(core::render::RenderLayer::UI, -60, core::render::DrawText {
            .pos = { 82.0f, 43.0f }, .color = 0xFFD54AFFu, .fontId = 1u, .size = 16,
            .text = GameMenu::speedText(m_speedPercent), .centered = true });
    }

    void GameUIManager::renderMenu() {
        const int volume = core::app::SessionContext::instance().settings().volume;
        if (m_volumeChanged) {
            m_volumeChanged = false;
            m_renderQueue.emplace(core::render::RenderLayer::UI, -96,
                                  core::render::SetVolume { static_cast<float>(volume) });
            if (m_menu.isOpen()) {
                // Lets the player hear what was chosen.
                m_renderQueue.emplace(core::render::RenderLayer::UI, -96, core::render::PlaySound {
                    .cue = core::world::soundCueKey(core::world::SoundCue::Select)
                });
            }
        }
        if (m_menu.isOpen()) {
            m_renderQueue.emplace(core::render::RenderLayer::UI, -94,
                                  m_menu.view(menuMatch(), m_camera.viewportSize(), m_mousePos, volume, m_speedPercent));
        } else if (m_pausedByKey) {
            const auto& registry = core::data::DataRegistry::global();
            m_renderQueue.emplace(core::render::RenderLayer::UI, -94, core::render::UpdateGameMenu {
                .title = registry.text("pause.title"),
                .hint = registry.text("pause.hint")
            });
        }
    }

    void GameUIManager::handleGameplayInput(const command::GameplayInputCommand& cmd) {
        if (!canOrder()) {
            return;
        }
        switch (cmd.action()) {
            case command::GameplayInputAction::Move:
                m_worldOrderMode = WorldOrderMode::Move;
                break;
            case command::GameplayInputAction::Attack:
            case command::GameplayInputAction::AttackMove:
                m_worldOrderMode = WorldOrderMode::AttackMove;
                break;
            case command::GameplayInputAction::Gather:
                m_worldOrderMode = WorldOrderMode::Gather;
                break;
            case command::GameplayInputAction::Stop:
                m_logicBus.push(std::make_unique<command::StopCommand>(-1));
                break;
            case command::GameplayInputAction::HoldPosition:
                m_logicBus.push(std::make_unique<command::HoldPositionCommand>(-1));
                break;
            case command::GameplayInputAction::Split:
                m_logicBus.push(std::make_unique<command::SplitCommand>());
                break;
            case command::GameplayInputAction::CancelProduction:
                m_logicBus.push(std::make_unique<command::CancelProductionCommand>(-1));
                break;
            case command::GameplayInputAction::TrainUnit:
                // buildingId -1 = use current selection, no unit = the building's
                // default unit. The logic layer resolves both against the selection.
                m_logicBus.push(std::make_unique<command::TrainUnitCommand>(-1));
                break;
            case command::GameplayInputAction::Build: {
                core::type::TypeId building;
                {
                    const auto lock = m_world.acquireReadLock();
                    building = hotkeyBuilding();
                }
                armBuildPlacement(building);
                break;
            }
            case command::GameplayInputAction::Patrol:
                m_worldOrderMode = WorldOrderMode::Patrol;
                break;
            case command::GameplayInputAction::Repair: {
                const auto lock = m_world.acquireReadLock();
                if (queries::selectionRepairs(m_world, m_world.localPlayerId())) {
                    m_worldOrderMode = WorldOrderMode::Repair;
                }
                break;
            }
            case command::GameplayInputAction::AutoRepair:
                m_logicBus.push(std::make_unique<command::AutoRepairCommand>(!m_autoRepairs));
                break;
            case command::GameplayInputAction::Descend: {
                const auto lock = m_world.acquireReadLock();
                if (!selectedGates(m_world).empty()) m_worldOrderMode = WorldOrderMode::Descend;
                break;
            }
            case command::GameplayInputAction::HoldPacts: {
                const auto lock = m_world.acquireReadLock();
                m_logicBus.push(std::make_unique<command::HoldPactsCommand>(
                    !std::as_const(m_world).pacts(m_world.localPlayerId()).held));
                break;
            }
            case command::GameplayInputAction::ReturnResource:
            case command::GameplayInputAction::UseAbility:
                // An ability has a button of its own (AbilitySelectCommand), and returning goods has none.
                break;
        }
    }


    float GameUIManager::tickAlphaNow(
        const std::chrono::steady_clock::time_point now) const {
        if (!m_tickClockSeeded || m_measuredTickSeconds <= 0.0f) {
            return 1.0f;
        }
        const float elapsed =
            std::chrono::duration<float>(now - m_lastTickSeenAt).count();
        return std::clamp(elapsed / m_measuredTickSeconds, 0.0f, 1.0f);
    }

    void GameUIManager::update() {
        // 틱이 바뀐 순간의 벽시계를 기록해 두고, 그 뒤 흐른 비율을 보간 계수로 쓴다.
        // 이 함수는 프레임마다 호출되므로 틱(30Hz) 변화를 최대 한 프레임 늦게
        // 감지한다 — 렌더가 그만큼 더 뒤를 따라갈 뿐 어긋나지는 않는다.
        const auto nowWall = std::chrono::steady_clock::now();
        const auto worldTick = m_world.currentTick();
        if (!m_tickClockSeeded) {
            m_lastSeenTick = worldTick;
            m_lastTickSeenAt = nowWall;
            m_tickClockSeeded = true;
        } else if (worldTick != m_lastSeenTick) {
            const float observed =
                std::chrono::duration<float>(nowWall - m_lastTickSeenAt).count();
            const auto ticksPassed = static_cast<float>(
                worldTick > m_lastSeenTick ? worldTick - m_lastSeenTick : 1);
            // 여러 틱이 한 프레임에 지나갔으면 나눠서 한 틱분으로 만든다.
            // 튀는 값이 보간을 망치지 않게 지수 평활 + 넉넉한 클램프.
            const float perTick = observed / ticksPassed;
            if (perTick > 0.001f && perTick < 1.0f && !m_pausedSinceTick) {
                m_measuredTickSeconds = m_measuredTickSeconds * 0.8f + perTick * 0.2f;
            }
            m_lastSeenTick = worldTick;
            m_lastTickSeenAt = nowWall;
            m_pausedSinceTick = false;
        }
        m_pausedSinceTick = m_pausedSinceTick || isPaused();
        const core::viewmodel::ViewSyncContext syncCtx {
            .tick = worldTick,
            .tickAlpha = tickAlphaNow(nowWall)
        };

        // 첫 프레임은 이전 시각이 없으므로 스크롤하지 않는다.
        const float frameSeconds = m_lastFrameAt == std::chrono::steady_clock::time_point {}
            ? 0.0f
            : std::min(std::chrono::duration<float>(nowWall - m_lastFrameAt).count(), kMaxScrollFrameSeconds);
        m_lastFrameAt = nowWall;

        if (m_cursor && !m_menu.isOpen()) {
            const auto& vp = m_camera.viewportSize();
            core::model::Vector2D delta{0.0f, 0.0f};
            // 화면 갱신은 주사율을 따르므로 프레임 수가 아니라 경과 시간으로 이동량을 정한다.
            const float step = kEdgeScrollPixelsPerSecond * frameSeconds;

            // Edge-scroll continues while the cursor rests near the viewport border, over
            // the console too: that covers the whole lower edge.
            if (m_cursor->x <= kEdgeThreshold)          delta.x -= step;
            if (m_cursor->x >= vp.x - kEdgeThreshold)   delta.x += step;
            if (m_cursor->y <= kEdgeThreshold)          delta.y -= step;
            if (m_cursor->y >= vp.y - kEdgeThreshold)   delta.y += step;

            // 카메라는 정수 픽셀만 움직인다(소수 위치는 타일과 글자를 흐리게 한다).
            // 남은 소수는 다음 프레임으로 넘겨야 고주사율에서 느려지지 않는다.
            const auto wholePixels = [](const float move, float& remainder) {
                if (move == 0.0f) {
                    remainder = 0.0f;
                    return 0.0f;
                }
                const float total = move + remainder;
                const float whole = std::trunc(total);
                remainder = total - whole;
                return whole;
            };
            delta = {wholePixels(delta.x, m_scrollRemainder.x), wholePixels(delta.y, m_scrollRemainder.y)};
            if (delta.x != 0.0f || delta.y != 0.0f)
                m_camera.moveBy(delta);
        }

        for (auto it = m_viewModels.begin(); it != m_viewModels.end();) {
            auto &vm = *it;

            if (!vm || vm->expired()) {
                it = m_viewModels.erase(it);
                continue;
            }

            if (vm->visible()) {
                vm->update(syncCtx);
            }

            ++it;
        }
    }

    void GameUIManager::render() {
        m_renderQueue.clear();

        if (m_terrain) {
            m_renderQueue.emplace(
                core::render::RenderLayer::World, -100, core::render::DrawTerrain { m_terrain });
        }

        const auto& registry = core::data::DataRegistry::global();
        const bool usesRemains = registry.usesRemains(queries::raceOf(m_world, m_world.localPlayerId()));
        m_renderQueue.emplace(
            core::render::RenderLayer::UI,
            -100,
            core::render::UpdateHudResources {
                m_world.playerResources(m_world.localPlayerId()),
                usesRemains ? registry.remainsRule().mostStored : 0,
                registry.usesPacts(queries::raceOf(m_world, m_world.localPlayerId()))
                    ? static_cast<int>(std::as_const(m_world).pacts(m_world.localPlayerId()).waiting.size()) : -1
            }
        );

        core::render::UpdateHudSelection selection {};
        const auto& texts = core::data::DataRegistry::global();

        // The panel and the command buttons describe one selected element: the first of the
        // player's own, since only those take orders, or else the first of anyone's.
        const core::model::IGameElement* primary = nullptr;
        for (const auto& element : m_world.getElements()) {
            const auto* candidate = dynamic_cast<const core::model::IGameElement*>(element.get());
            if (!candidate || !candidate->state().selected ||
                candidate->getAction() == core::model::ActionType::Dead) {
                continue;
            }
            if (candidate->getTeamId() == m_world.localPlayerId()) {
                primary = candidate;
                selection.takesOrders = true;
                break;
            }
            if (!primary) {
                primary = candidate;
            }
        }

        for (const auto& element : m_world.getElements()) {
            auto gameElement = std::dynamic_pointer_cast<core::model::IGameElement>(element);
            if (!gameElement ||
                !gameElement->state().selected ||
                gameElement->getAction() == core::model::ActionType::Dead) {
                continue;
            }

            ++selection.selectedCount;

            // Classify every selected element so the multi-selection portrait strip
            // can show one entry per unit (capped to keep the render command small).
            core::render::HudPortrait portrait;
            portrait.entityIndex = gameElement->entityId().index;
            portrait.entityGeneration = gameElement->entityId().generation;
            portrait.team = gameElement->getTeamId();
            if (auto unit = std::dynamic_pointer_cast<core::model::Unit>(element)) {
                portrait.kind = (unit->canBuild() || unit->canGather())
                    ? core::render::HudSelectionKind::Worker
                    : core::render::HudSelectionKind::CombatUnit;
                portrait.unit = unit->typeId();
                portrait.iconPath = core::data::DataRegistry::global().unitOrDefault(unit->typeId()).portrait;
                const float maxHp = unit->getMaxHp();
                portrait.hp01 = maxHp > 0.0f ? unit->getHp() / maxHp : 0.0f;
            } else if (auto building = std::dynamic_pointer_cast<core::model::Building>(element)) {
                portrait.kind = core::render::HudSelectionKind::Building;
                // The data has one portrait for all players. The picture in the game has the owner's colour.
                const auto* picture = core::data::DataRegistry::global().sprite(core::viewmodel::buildingSpriteKey(*building));
                portrait.iconPath = picture ? picture->texture
                    : core::data::DataRegistry::global().buildingOrDefault(building->typeId()).portrait;
                const float maxHp = building->getMaxHp();
                portrait.hp01 = maxHp > 0.0f ? building->getHp() / maxHp : 0.0f;
            } else if (std::dynamic_pointer_cast<core::model::ResourceNode>(element)) {
                portrait.kind = core::render::HudSelectionKind::Resource;
            }
            constexpr std::size_t kMaxPortraits = 24;
            if (selection.portraits.size() < kMaxPortraits) {
                selection.portraits.push_back(portrait);
            }

            if (gameElement.get() == primary) {
                selection.hasPrimaryUnit = true;

                if (auto unit = std::dynamic_pointer_cast<core::model::Unit>(element)) {
                    const auto workplace = std::dynamic_pointer_cast<core::model::Building>(
                        m_world.resolve(unit->buildTargetId()));
                    selection.primaryName = unitName(unit->typeId());
                    selection.about = unitAbout(unit->typeId());
                    auto matchups = unitMatchups(m_world, *unit);
                    selection.strongAgainst = std::move(matchups.strongAgainst);
                    selection.weakAgainst = std::move(matchups.weakAgainst);
                    selection.action = texts.text(workplace && workplace->isComplete()
                        ? "state.repair" : stateKey(unit->getAction()));
                    selection.hp = unit->getHp();
                    selection.maxHp = unit->getMaxHp();
                    selection.hasCombatStats = true;
                    selection.armed = unit->isArmed();
                    selection.attackDamage = unit->getAttackDamage();
                    selection.attackBonus = unit->attackBonus();
                    if (unit->isHealing()) selection.action = texts.text(unit->canRepair() ? "state.repair" : "state.heal");
                    if (unit->isReshaping()) selection.action = texts.text(unit->reshaping()->target.valid() ? "state.fuse" : "state.split");
                    if (const int hauls = core::data::DataRegistry::global().unitOrDefault(unit->typeId()).hauls; hauls > 0) {
                        auto cargo = texts.text("state.cargo_of_remains");
                        core::data::fillIn(cargo, "{state}", selection.action);
                        core::data::fillIn(cargo, "{count}", std::to_string(unit->grave().remains));
                        core::data::fillIn(cargo, "{most}", std::to_string(hauls));
                        selection.action = std::move(cargo);
                    } else if (const int ticks = unit->grave().ticksLeft; ticks > 0) {
                        auto life = texts.text("state.life_left");
                        core::data::fillIn(life, "{state}", selection.action);
                        core::data::fillIn(life, "{seconds}", std::to_string((ticks + core::sim::kLogicTickHz - 1) / core::sim::kLogicTickHz));
                        selection.action = std::move(life);
                    }
                    if (const auto* ability = unit->ability()) {
                        selection.mp = unit->mp();
                        selection.maxMp = ability->mpMost;
                    }
                    if (unit->isCasting()) selection.action = texts.text("state.cast");
                    for (const auto& effect : unit->effects()) {
                        selection.action += " · ";
                        selection.action += effectText(effect);
                    }
                    selection.canRepair = unit->canRepair();
                    selection.armor = unit->getArmor();
                    selection.attackRange = unit->getAttackRange();
                    selection.groundOnly = unit->isArmed() && !unit->attacksAir();
                    selection.kind = (unit->canBuild() || unit->canGather())
                        ? core::render::HudSelectionKind::Worker
                        : core::render::HudSelectionKind::CombatUnit;
                } else if (auto building = std::dynamic_pointer_cast<core::model::Building>(element)) {
                    selection.primaryName = buildingName(building->typeId());
                    selection.about = buildingAbout(building->typeId());
                    selection.action = texts.text(!building->isComplete() ? "state.build"
                        : building->trainQueueSize() > 0 || !queries::conversionsAt(m_world, *building).empty()
                        ? "state.train" : "state.idle");
                    selection.hp = building->getHp();
                    selection.maxHp = building->getMaxHp();
                    selection.kind = core::render::HudSelectionKind::Building;
                    const auto& registry = core::data::DataRegistry::global();
                    const auto& bdata = registry.buildingOrDefault(building->typeId());
                    selection.producesUnits = !bdata.produces.empty() || !bdata.attunes.kinds.empty();
                    selection.underConstruction = !building->isComplete();
                    selection.showsAutoRepair = bdata.autoRepairRadius > 0.0f;
                    m_autoRepairs = selection.autoRepairs = building->isAutoRepairing();
                    if (selection.takesOrders && building->isComplete()) {
                        const auto& pacts = std::as_const(m_world).pacts(m_world.localPlayerId());
                        selection.showsDescend = bdata.descent.any();
                        selection.descendLocked = pacts.waiting.empty() || !pacts.coming.empty() || pacts.gateRest > 0;
                        selection.showsHoldPacts = bdata.deliversEvery > 0.0f;
                        selection.holdsPacts = pacts.held;
                        if (selection.showsDescend || selection.showsHoldPacts) {
                            selection.action = pactsText(pacts, *building, selection.action);
                        }
                    }
                    selection.buildProgress01 = building->buildProgress01();
                    // Several of one type train as one, so the queue is that of all of them.
                    const auto producers = selection.takesOrders
                        ? queries::selectedProducers(m_world, m_world.localPlayerId()) : std::vector { building };
                    fillTrainQueue(selection, m_world, producers);
                    const auto trainer = selection.takesOrders
                        ? queries::nextToTrain(m_world, m_world.localPlayerId()) : building;
                    // Production list: one entry per unit, locked while an order for it is refused.
                    const auto first = ProductionSystem::defaultUnitFor(building->typeId());
                    const auto offer = [&](const core::type::TypeId kind, const bool finishedElsewhere) {
                        const auto refusal = queries::trainRefusal(m_world, *trainer, kind);
                        auto tooltip = trainTooltip(m_world, *trainer, kind, refusal);
                        if (kind == first) tooltip.hotkey = "T";
                        selection.trainOptions.push_back(
                            { kind, finishedElsewhere, unitName(kind), refusal.refused(),
                              trainCommandIconKey(kind), std::move(tooltip) });
                    };
                    for (const auto kind : bdata.produces) offer(kind, false);
                    for (const auto kind : bdata.attunes.kinds) offer(kind, false);
                    for (const auto kind : bdata.sendsOnTo) offer(kind, true);
                } else if (auto resource = std::dynamic_pointer_cast<core::model::ResourceNode>(element)) {
                    const bool isGold = resource->type() == core::model::ResourceNode::ResourceType::Gold;
                    selection.primaryName = texts.text(isGold ? "resource.gold" : "resource.mana");
                    selection.about = texts.text(isGold ? "resource.gold.about" : "resource.mana.about");
                    selection.hp = resource->remaining();
                    selection.maxHp = resource->totalAmount();
                    selection.kind = core::render::HudSelectionKind::Resource;
                }
            }
        }

        // Worker build submenu: what the race builds, locked while an order for it is refused.
        if (selection.kind == core::render::HudSelectionKind::Worker) {
            const auto& registry = core::data::DataRegistry::global();
            const auto hotkey = hotkeyBuilding();
            for (const auto building : queries::raceOf(m_world, m_world.localPlayerId()).buildings) {
                const auto refusal = queries::buildRefusal(m_world, m_world.localPlayerId(), building);
                auto tooltip = buildTooltip(m_world, m_world.localPlayerId(), building, refusal);
                if (building == hotkey) tooltip.hotkey = "B";
                selection.buildOptions.push_back(
                    { building, registry.buildingOrDefault(building).isResearch, buildingName(building),
                      refusal.refused(), buildCommandIconKey(building), std::move(tooltip) });
            }
        }
        m_shownAbilities.clear();
        // Their abilities, and what the selected spirits can become together: every kind that two of them make.
        if (selection.takesOrders && selection.kind == core::render::HudSelectionKind::CombatUnit) {
            const auto& registry = core::data::DataRegistry::global();
            const auto own = selectedOwnUnits(m_world);
            struct Shown {
                int casters { 0 };
                int onTheirOwn { 0 };
                int mp { 0 };
            };
            std::vector<std::pair<core::type::TypeId, Shown>> abilities;
            for (const auto& weak : own) {
                const auto unit = std::dynamic_pointer_cast<core::model::Unit>(weak.lock());
                if (!unit || !unit->ability()) continue;
                auto known = std::ranges::find(abilities, unit->abilityId(), &std::pair<core::type::TypeId, Shown>::first);
                if (known == abilities.end()) known = abilities.insert(known, { unit->abilityId(), {} });
                ++known->second.casters;
                known->second.onTheirOwn += unit->cast().runsItself ? 1 : 0;
                known->second.mp = std::max(known->second.mp, unit->mp());
            }
            // By their keys, so that a button does not change its place with the order of the units.
            std::ranges::sort(abilities, {}, [&registry](const auto& one) { return registry.ability(one.first)->hotkey; });
            for (const auto& [id, shown] : abilities) {
                const auto refusal = AbilitySystem::castersRefusal(own, id);
                const bool runsItself = shown.onTheirOwn == shown.casters;
                std::string label = abilityName(id);
                if (refusal.reason == core::world::RefusalReason::AbilityRests) {
                    label = registry.text("ability.rests");
                    core::data::fillIn(label, "{seconds}", std::to_string(refusal.waitSeconds));
                }
                selection.abilities.push_back({ id, std::move(label), "command.ability." + std::string { id.str() },
                                                refusal.refused(), runsItself,
                                                abilityTooltip(*registry.ability(id), shown.mp, runsItself, refusal) });
                m_shownAbilities.emplace_back(id, runsItself);
            }
            for (const auto kind : registry.fusions()) {
                const auto refusal = FusionSystem::fuseRefusal(m_world, own, kind);
                if (refusal.reason == core::world::RefusalReason::NothingToFuse) continue;
                selection.fuseOptions.push_back({ kind, false, unitName(kind), refusal.refused(), trainCommandIconKey(kind),
                                                  fuseTooltip(m_world, m_world.localPlayerId(), kind, refusal) });
            }
            const auto split = FusionSystem::splitRefusal(m_world, own);
            selection.showsSplit = split.reason != core::world::RefusalReason::NothingToSplit;
            selection.splitLocked = split.refused();
        }
        // The submenu goes away with the worker it belongs to.
        m_buildMenuOpen = m_buildMenuOpen && selection.takesOrders &&
                          selection.kind == core::render::HudSelectionKind::Worker;
        selection.buildMenuOpen = m_buildMenuOpen;
        selection.buildMenuResearch = m_buildMenuResearch;

        m_renderQueue.emplace(
            core::render::RenderLayer::UI,
            -99,
            std::move(selection)
        );

        if (!m_world.isReplayActive() && m_world.gameResult() == core::world::GameResult::InProgress) {
            const auto idle = queries::idleWorkers(m_world, m_world.localPlayerId()).size();
            if (idle > 0) {
                m_renderQueue.emplace(core::render::RenderLayer::UI, -99,
                                      core::render::UpdateIdleWorkers { static_cast<int>(idle) });
            }
        }

        renderAbilityAim();

        // How far the gates reach, and the place under the cursor in the color of the answer.
        if (m_worldOrderMode == WorldOrderMode::Descend && m_hasMousePos) {
            const auto worldPos = m_camera.screenToWorld(m_mousePos);
            const auto gates = selectedGates(m_world);
            bool possible = false;
            for (const auto& gate : gates) {
                const auto [x, y] = gate->getPosition();
                const float reach = core::data::DataRegistry::global().buildingOrDefault(gate->typeId()).descent.reach;
                m_renderQueue.emplace(core::render::RenderLayer::World, -3, core::render::DrawCircle {
                    .cx = x, .cy = y, .radius = reach, .border_color = 0xC0E0507Au, .color = 0x18E0507Au });
                possible = possible || !RiftSystem::descendRefusal(m_world, *gate, worldPos).refused();
            }
            m_renderQueue.emplace(core::render::RenderLayer::World, 50, core::render::DrawCircle {
                .cx = worldPos.x, .cy = worldPos.y, .radius = kRiftRadius,
                .border_color = possible ? 0xFF44EE44u : 0xFFEE2222u, .color = possible ? 0x4044EE44u : 0x40EE2222u });
            if (gates.empty()) m_worldOrderMode = WorldOrderMode::Attack;
        }

        // Build placement preview: a green (placeable) / red (blocked) footprint
        // ghost tracks the cursor while build mode is armed (Epic 0.5.2).
        if (m_worldOrderMode == WorldOrderMode::Build && m_hasMousePos) {
            const auto& data = core::data::DataRegistry::global().buildingOrDefault(m_pendingBuilding);
            const auto& tf = m_world.gridTransform();
            const core::model::Vector2D worldPos = m_camera.screenToWorld(m_mousePos);
            // The same question the order asks, so the color matches the answer.
            const auto [center, problem] = ConstructionSystem::placementAt(m_world, data, worldPos);
            bool placeable = problem == core::world::RefusalReason::None;

            // The builder that takes the order has to be able to walk there.
            const auto builder = queries::selectedBuilder(m_world, m_world.localPlayerId());
            if (builder && placeable) {
                placeable = ConstructionSystem::canReachSite(m_world, *builder, center, data);
            }

            const core::model::Vector2D half {
                static_cast<float>(data.footprintWidth) * tf.tileSize * 0.5f,
                static_cast<float>(data.footprintHeight) * tf.tileSize * 0.5f
            };
            const core::model::Vector2D topLeft { center.x - half.x, center.y - half.y };
            const core::model::Vector2D bottomRight { center.x + half.x, center.y + half.y };

            m_renderQueue.emplace(
                core::render::RenderLayer::World,
                50,  // above world sprites so the ghost reads clearly
                core::render::DrawRect {
                    .rect = core::model::Rect{ topLeft, bottomRight },
                    .border_color = placeable ? 0x44EE44FFu : 0xEE2222FFu,
                    .color        = placeable ? 0x44EE4440u : 0xEE222240u
                });
        }

        std::string cursorKey = "default";

        if (m_isDragging) {
            cursorKey = "drag";
        } else if (m_worldOrderMode == WorldOrderMode::Move ||
                   m_worldOrderMode == WorldOrderMode::Patrol ||
                   m_worldOrderMode == WorldOrderMode::Gather ||
                   m_worldOrderMode == WorldOrderMode::Repair ||
                   m_worldOrderMode == WorldOrderMode::Descend ||
                   m_worldOrderMode == WorldOrderMode::Ability) {
            cursorKey = "move";
        } else if (m_worldOrderMode == WorldOrderMode::AttackMove) {
            // Attack-move is an armed order (A then right-click): always show the
            // attack cursor so the player can see the mode is active before clicking.
            cursorKey = "attack";
        } else if (m_worldOrderMode == WorldOrderMode::Attack) {
            // Default mode: only the targeted-attack cursor when over an enemy.
            core::model::Vector2D worldPos = m_camera.screenToWorld(m_mousePos);
            for (const auto& element : m_world.getElements()) {
                auto unit = std::dynamic_pointer_cast<core::model::Unit>(element);
                if (unit && m_world.areEnemies(m_world.localPlayerId(), unit->getTeamId()) &&
                    unit->getAction() != core::model::ActionType::Dead) {
                    if (core::manager::queries::clickHit(*unit, worldPos).isOnPicture()) {
                        cursorKey = "attack";
                        break;
                    }
                }
            }
        }

        m_renderQueue.emplace(
            core::render::RenderLayer::UI,
            -98,
            core::render::UpdateHudCursor { cursorKey }
        );

        // A world position is "seen" only where the local player currently has
        // vision. World events (combat, deaths, on-map effects) outside that are
        // hidden and silenced; player UI/order cues always play.
        const auto& fogState = m_world.fog();
        const auto& gridTf = m_world.gridTransform();
        const auto seenAt = [&](const core::model::Vector2D& p) {
            const auto cell = gridTf.worldToGrid(p);
            return fogState.get(cell.x, cell.y) == core::map::FogOfWar::State::Visible;
        };
        const auto isWorldSound = [](const core::world::SoundCue cue) {
            switch (cue) {
                case core::world::SoundCue::AttackFire:
                case core::world::SoundCue::Hit:
                case core::world::SoundCue::Death:
                case core::world::SoundCue::Explosion:
                    return true;  // emitted at a map location; gate by vision
                default:
                    return false;  // player select/order/economy/result cues
            }
        };

        for (const auto& event : core::world::feedbackEvents(m_world)) {
            if (event.serial <= m_lastFeedbackSerial) {
                continue;
            }
            // Advance the serial even when skipped so the event isn't re-checked.
            m_lastFeedbackSerial = std::max(m_lastFeedbackSerial, event.serial);
            if (isWorldSound(event.cue) && event.ownerId != m_world.localPlayerId() && !seenAt(event.position)) {
                continue;  // combat/death sound from beyond the player's sight
            }
            m_renderQueue.emplace(
                core::render::RenderLayer::UI,
                -96,
                core::render::PlaySound {
                    .cue = core::world::soundCueKey(event.cue),
                    .volume = event.volume
                });
        }

        renderAttackAlarm();  // before the notice, which shows its words
        renderNotice();
        renderSpeed();
        renderMenu();

        for (const auto& effect : core::world::activeEffects(m_world)) {
            // A player's lost building took its view of the place with it.
            if (effect.ownerId != m_world.localPlayerId() && !seenAt(effect.position)) {
                continue;  // on-map effect outside the player's current vision
            }
            emitRuntimeEffect(m_renderQueue, effect);
        }

        for (auto &element: m_elements) {
            element->buildRenderCommands(m_renderQueue);
        }

        // Fog of war: hide enemy elements that are not in the player's current
        // vision, and shroud unexplored/explored tiles.
        const auto& fog = m_world.fog();
        const auto& tf = m_world.gridTransform();
        const float tile = tf.tileSize;

        std::unordered_set<const void*> hiddenByFog;
        for (const auto& element : m_world.getElements()) {
            auto ge = std::dynamic_pointer_cast<core::model::IGameElement>(element);
            if (!ge || !m_world.areEnemies(m_world.localPlayerId(), ge->getTeamId())) {
                continue;  // own, allied and neutral elements are always drawn
            }
            const auto cell = tf.worldToGrid(ge->getPosition());
            if (fog.get(cell.x, cell.y) != core::map::FogOfWar::State::Visible) {
                hiddenByFog.insert(element.get());
            }
        }

        // Bodies lie under everything that walks over them. They turn pale before they are gone.
        for (const auto& one : m_world.remains()) {
            if (seenAt(one.position)) emitRemains(m_renderQueue, one);
        }

        // Everybody who sees the place is warned of what comes there, friend and enemy alike.
        const auto omen = [&](const core::model::Vector2D& at, const float radius, const int ticksLeft, const int team) {
            if (team != m_world.localPlayerId() && !seenAt(at)) return;
            // A bright ring closes in on the middle once in every second.
            const float beat = static_cast<float>(ticksLeft % core::sim::kLogicTickHz) / static_cast<float>(core::sim::kLogicTickHz);
            m_renderQueue.emplace(core::render::RenderLayer::World, -3, core::render::DrawCircle {
                .cx = at.x, .cy = at.y, .radius = radius, .border_color = 0xE0E0507Au, .color = 0x50701838u });
            m_renderQueue.emplace(core::render::RenderLayer::World, -3, core::render::DrawCircle {
                .cx = at.x, .cy = at.y, .radius = std::max(4.0f, radius * beat), .border_color = 0xFFFFB0C8u, .color = 0u });
        };
        const auto ring = [&](const core::model::Vector2D& at, const float radius, const std::uint32_t color, const std::uint32_t fill) {
            m_renderQueue.emplace(core::render::RenderLayer::World, -3, core::render::DrawCircle {
                .cx = at.x, .cy = at.y, .radius = radius, .border_color = color, .color = fill });
        };
        const auto& abilities = core::data::DataRegistry::global();
        for (const auto& zone : std::as_const(m_world).zones()) {
            const auto* ability = abilities.ability(zone.ability);
            if (!ability) continue;
            if (!ability->isZone) {
                omen(zone.spot, ability->radius, zone.ticksLeft, zone.team);
            } else if (zone.team == m_world.localPlayerId() || seenAt(zone.spot)) {
                ring(zone.spot, ability->radius, ability->color, (ability->color & 0x00FFFFFFu) | 0x40000000u);
            }
        }
        // A ring in the color of the ability around everybody it is at work on, and one that closes in
        // around the one who prepares it.
        for (const auto& element : m_world.getElements()) {
            const auto* unit = dynamic_cast<const core::model::Unit*>(element.get());
            if (!unit || unit->getAction() == core::model::ActionType::Dead || !seenAt(unit->getPosition())) continue;
            // Outside the ring of a selected unit.
            float radius = std::max(unit->getCollisionRadius() + 5.0f, 37.0f);
            if (const auto* own = unit->ability(); own && unit->isCasting()) {
                ring(unit->getPosition(), radius + 2.0f * static_cast<float>(unit->cast().windupTicks), own->color, 0u);
            }
            if (unit->isStunned()) {
                ring(unit->getPosition(), radius, 0xFFB4DCFFu, 0x5096C8FFu);
                radius += 3.0f;
            }
            for (const auto& effect : unit->effects()) {
                if (const auto* ability = abilities.ability(effect.ability)) {
                    ring(unit->getPosition(), radius, ability->color, effect.shield > 0.0f ? 0x3050C8FFu : 0u);
                    radius += 3.0f;
                }
            }
        }
        for (const auto& slot : m_world.players()) {
            const auto& pacts = std::as_const(m_world).pacts(slot.id);
            if (!pacts.coming.empty()) omen(pacts.spot, kRiftRadius, pacts.omenTicks, slot.id);
        }
        for (const auto& element : m_world.getElements()) {
            const auto* unit = dynamic_cast<const core::model::Unit*>(element.get());
            if (!unit || unit->arrival().omenTicks <= 0 || unit->getAction() == core::model::ActionType::Dead) continue;
            omen(unit->arrival().spot, core::data::DataRegistry::global().unitOrDefault(unit->typeId()).arrival.radius,
                 unit->arrival().omenTicks, unit->getTeamId());
        }

        // The line lies on the ground, and the flag further down stands above whatever is there.
        const auto rallies = shownRallies();
        for (const auto& [from, to] : rallies) {
            m_renderQueue.emplace(core::render::RenderLayer::World, 4, core::render::DrawDashedLine {
                .from = from, .to = to, .width = 3.0f, .color = 0xFFF2C0D0u });
        }

        for (auto &viewModel: m_viewModels) {
            if (hiddenByFog.count(viewModel->modelPtr())) {
                continue;  // enemy out of sight
            }
            viewModel->buildRenderCommands(m_renderQueue);
        }

        for (const auto& [from, to] : rallies) {
            m_renderQueue.emplace(core::render::RenderLayer::World, 90, core::render::DrawFlag {
                .foot = to,
                .color = core::model::usesBlueSprites(m_world.localPlayerId()) ? 0x3F8CFFFFu : 0xE84C3DFFu });
        }

        // Fog shroud (World layer, above sprites). The explored/unexplored memory is
        // sent as the tile grid; the currently-visible area is sent as world-space
        // circles so the renderer can reveal it pixel-smooth instead of tile-blocky.
        if (tile > 0.0f && fog.width() > 0 && fog.height() > 0) {
            core::render::DrawFog df;
            df.tileSize = tile;
            df.fogW = fog.width();
            df.fogH = fog.height();
            df.states.reserve(fog.states().size());
            for (const auto s : fog.states()) {
                df.states.push_back(static_cast<std::uint8_t>(s));
            }
            const auto& sources = m_world.visionSources();
            df.sources.reserve(sources.size());
            for (const auto& vs : sources) {
                df.sources.push_back({ vs.center.x, vs.center.y, vs.radius });
            }
            m_renderQueue.emplace(core::render::RenderLayer::World, 100, std::move(df));
        }

        // Minimap snapshot: world size, camera viewport, fog grid and entity blips
        // (fogged enemies omitted), consumed by the HUD overlay.
        {
            core::render::UpdateMinimap mm;
            const auto worldSize = mapWorldSize(m_world);
            const float worldW = worldSize.x;
            const float worldH = worldSize.y;
            mm.worldW = worldW;
            mm.worldH = worldH;
            if (worldW > 0.0f && worldH > 0.0f) {
                const auto camPos = m_camera.position();
                const auto& vp = m_camera.viewportSize();
                mm.camU = camPos.x / worldW;
                mm.camV = camPos.y / worldH;
                mm.camW = vp.x / worldW;
                mm.camH = vp.y / worldH;
            }
            mm.fogW = fog.width();
            mm.fogH = fog.height();
            mm.fog.reserve(fog.states().size());
            for (const auto s : fog.states()) {
                mm.fog.push_back(static_cast<std::uint8_t>(s));
            }
            mm.terrain = m_terrain;
            if (worldW > 0.0f && worldH > 0.0f) {
                for (const auto& element : m_world.getElements()) {
                    auto ge = std::dynamic_pointer_cast<core::model::IGameElement>(element);
                    if (!ge || ge->getAction() == core::model::ActionType::Dead) {
                        continue;
                    }
                    if (hiddenByFog.count(element.get())) {
                        continue;  // don't reveal fogged enemies on the minimap
                    }
                    const int team = ge->getTeamId();
                    // 0 = own/allied, 1 = enemy, 2 = neutral (resources).
                    const int local = m_world.localPlayerId();
                    const std::uint8_t dotTeam =
                        m_world.areAllies(local, team) ? 0
                        : (m_world.areEnemies(local, team) ? 1 : 2);
                    const auto p = ge->getPosition();
                    mm.dots.push_back({ p.x / worldW, p.y / worldH, dotTeam });
                }
                for (const auto& rally : rallies) {
                    mm.flags.push_back({ rally.to.x / worldW, rally.to.y / worldH });
                }
                for (const auto& ping : m_attackAlerts.pings(m_world.currentTick())) {
                    mm.pings.push_back({ ping.position.x / worldW, ping.position.y / worldH, ping.age });
                }
            }
            m_renderQueue.emplace(core::render::RenderLayer::UI, -97, std::move(mm));
        }

        // Debug overlay (F3): deterministic tick + world hash, and where the selected one stands.
        if (m_showDebugOverlay) {
            char buf[128];
            const int written = std::snprintf(buf, sizeof(buf), "tick %llu   hash %016llx",
                                              static_cast<unsigned long long>(m_world.currentTick()),
                                              static_cast<unsigned long long>(m_world.worldHash()));
            if (primary) {
                const auto at = primary->getPosition();
                std::snprintf(buf + written, sizeof(buf) - static_cast<std::size_t>(written), "   at %.0f, %.0f", at.x, at.y);
            }
            m_renderQueue.emplace(
                core::render::RenderLayer::UI,
                -60,
                core::render::DrawText {
                    .pos = { 12.0f, 12.0f },
                    .color = 0xE6F2FFFFu,  // light, opaque (0xRRGGBBAA)
                    .fontId = 1u,
                    .size = 18,
                    .text = buf
                });
        }

        renderResultScreen(m_renderQueue, m_world, m_camera.viewportSize());

        // Shadows lie below every unit and flashes above, whoever emitted them first.
        m_renderQueue.sort();
    }

    void GameUIManager::syncWithWorld() {
        // Camera panning is constrained by the authored terrain, not by entity extents.
        m_camera.setWorldSize(mapWorldSize(m_world));
        syncTerrain();

        // Open the match looking at the player's base instead of the map corner.
        // Done once, the first sync where the world is populated. Prefers the player
        // main building, then any player building, then any player unit.
        if (!m_cameraCentered) {
            core::model::Vector2D focus {};
            bool found = false;
            for (const auto& element : m_world.getElements()) {
                auto building = std::dynamic_pointer_cast<core::model::Building>(element);
                if (building && building->getTeamId() == m_world.localPlayerId() &&
                    building->isMainBuilding()) {
                    focus = building->getPosition();
                    found = true;
                    break;
                }
            }
            if (!found) {
                for (const auto& element : m_world.getElements()) {
                    auto ge = std::dynamic_pointer_cast<core::model::IGameElement>(element);
                    if (ge && ge->getTeamId() == m_world.localPlayerId() &&
                        ge->getAction() != core::model::ActionType::Dead) {
                        focus = ge->getPosition();
                        found = true;
                        break;
                    }
                }
            }
            if (found) {
                centerCameraOn(focus);
                m_cameraCentered = true;
            }
        }

        // 1. Drop the view models of what is gone. Loading a game and starting over replace everything
        // in the world, but the view models of buildings, resources and projectiles keep the old ones
        // alive, so those never expire by themselves.
        std::unordered_set<const void*> present;
        for (const auto& element : m_world.getElements()) present.insert(element.get());
        for (const auto& projectile : m_world.projectiles()) present.insert(projectile.get());
        std::erase_if(m_viewModels, [&present](const auto& vm) {
            return vm->expired() || !present.contains(vm->modelPtr());
        });

        // 2. Logic에 있는데 ViewModel 없는 것 생성
        for (auto element: m_world.getElements()) {
            if (!hasViewModelFor(element)) {
                if (auto unit = std::dynamic_pointer_cast<core::model::Unit>(element)) {
                    m_viewModels.push_back(
                        std::make_shared<core::viewmodel::UnitViewModel>(unit)
                    );
                } else if (auto building = std::dynamic_pointer_cast<core::model::Building>(element)) {
                    m_viewModels.push_back(
                        std::make_shared<core::viewmodel::BuildingViewModel>(building)
                    );
                } else if (auto resource = std::dynamic_pointer_cast<core::model::ResourceNode>(element)) {
                    m_viewModels.push_back(
                        std::make_shared<core::viewmodel::ResourceNodeViewModel>(resource)
                    );
                }
            }
        }

        // Projectiles live outside m_elements; give each a view model too.
        for (const auto& projectile : m_world.projectiles()) {
            const void* target = projectile.get();
            const bool exists = std::any_of(m_viewModels.begin(), m_viewModels.end(),
                [target](const auto& vm) { return vm->modelPtr() == target; });
            if (!exists) {
                m_viewModels.push_back(
                    std::make_shared<core::viewmodel::ProjectileViewModel>(projectile));
            }
        }
    }

    void GameUIManager::syncTerrain() {
        if (m_terrain && m_terrainRevision == m_world.terrainRevision()) {
            return;
        }
        auto grid = std::make_shared<core::render::TerrainGrid>();
        grid->tileSize = m_world.gridTransform().tileSize;
        grid->width = m_world.gridWidth();
        grid->height = m_world.gridHeight();
        grid->blocked.reserve(static_cast<std::size_t>(grid->width) * grid->height);
        for (int y = 0; y < grid->height; ++y) {
            for (int x = 0; x < grid->width; ++x) {
                grid->blocked.push_back(m_world.isTileBlocked(x, y) ? 1 : 0);
            }
        }
        m_terrain = std::move(grid);
        m_terrainRevision = m_world.terrainRevision();
    }

    bool GameUIManager::hasViewModelFor(const std::shared_ptr<core::model::IElement> &element) const {
        if (!element)
            return false;

        const void *target = element.get();

        for (const auto &vm: m_viewModels) {
            if (vm->modelPtr() == target) {
                return true;
            }
        }
        return false;
    }
}

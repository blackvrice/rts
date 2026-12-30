// GameUIManager: the buttons, the aim and the marks of abilities, and the warnings on the ground.
#include "game/game/GameUIManager.hpp"

#include <algorithm>
#include <cmath>
#include <string>
#include <utility>

#include "core/command/LogicCommand.hpp"
#include "core/command/LogicCommandBus.hpp"
#include "core/data/AbilityData.hpp"
#include "core/data/DataRegistry.hpp"
#include "core/manager/CameraManager.hpp"
#include "core/map/FogOfWar.hpp"
#include "core/model/Unit.hpp"
#include "core/render/RenderCommand.hpp"
#include "core/render/RenderQueue.hpp"
#include "core/sim/SimClock.hpp"
#include "core/world/GameWorld.hpp"
#include "core/world/WorldRuntimeServices.hpp"
#include "game/game/CommandTooltip.hpp"
#include "game/game/OrderNotice.hpp"
#include "game/game/systems/AbilitySystem.hpp"

namespace rts::core::manager {
    namespace {
        // What an ability did to the unit, and for how many seconds more.
        std::string effectText(const core::model::Unit::Effect& effect) {
            const int seconds = (effect.ticks + core::sim::kLogicTickHz - 1) / core::sim::kLogicTickHz;
            auto text = core::data::DataRegistry::global().text(effect.shield > 0.0f ? "ability.shield_left" : "ability.time_left");
            core::data::fillIn(text, "{name}", abilityName(effect.ability));
            core::data::fillIn(text, "{seconds}", std::to_string(seconds));
            core::data::fillIn(text, "{shield}", std::to_string(std::lround(effect.shield)));
            return text;
        }
    }

    std::vector<std::weak_ptr<core::model::IGameElement>> GameUIManager::selectedOwnUnits() const {
        std::vector<std::weak_ptr<core::model::IGameElement>> own;
        for (const auto& element : m_world.getElements()) {
            const auto unit = std::dynamic_pointer_cast<core::model::Unit>(element);
            if (unit && unit->state().selected && unit->getTeamId() == m_world.localPlayerId()) own.push_back(unit);
        }
        return own;
    }

    std::vector<std::weak_ptr<core::model::IGameElement>> GameUIManager::selectedOwnBuildings() const {
        std::vector<std::weak_ptr<core::model::IGameElement>> own;
        for (const auto& element : m_world.getElements()) {
            const auto building = std::dynamic_pointer_cast<core::model::Building>(element);
            if (building && building->state().selected && building->getTeamId() == m_world.localPlayerId()) own.push_back(building);
        }
        return own;
    }

    std::string GameUIManager::effectsText(const core::model::Unit& unit) {
        std::string text;
        for (const auto& effect : unit.effects()) text += " · " + effectText(effect);
        return text;
    }

    bool GameUIManager::isSeen(const core::model::Vector2D& worldPos) const {
        const auto cell = m_world.gridTransform().worldToGrid(worldPos);
        return m_world.fog().get(cell.x, cell.y) == core::map::FogOfWar::State::Visible;
    }

    void GameUIManager::chooseAbility(const core::type::TypeId ability) {
        const auto* data = core::data::DataRegistry::global().ability(ability);
        if (!data || !canOrder()) return;
        core::world::OrderRefusal refusal;
        core::model::Vector2D place;
        {
            const auto lock = m_world.acquireReadLock();
            const auto own = selectedOwnUnits();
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
        float radius = 0.0f;
        for (const auto& weak : selectedOwnUnits()) {
            const auto unit = std::dynamic_pointer_cast<core::model::Unit>(weak.lock());
            if (!data || !unit || unit->abilityId() != m_pendingAbility) continue;
            hasCaster = true;
            const auto& own = *unit->ability();  // research may have made it reach farther
            radius = own.radius;
            const auto [x, y] = unit->getPosition();
            m_renderQueue.emplace(core::render::RenderLayer::World, -3, core::render::DrawCircle {
                .cx = x, .cy = y, .radius = own.reach, .border_color = (data->color & 0x00FFFFFFu) | 0xC0000000u, .color = 0u });
            possible = possible || !AbilitySystem::refusalAt(m_world, *unit, worldPos).refused();
        }
        if (!hasCaster) {
            m_worldOrderMode = WorldOrderMode::Attack;
            return;
        }
        // One that is for a single unit gets a small circle around the cursor.
        m_renderQueue.emplace(core::render::RenderLayer::World, 50, core::render::DrawCircle {
            .cx = worldPos.x, .cy = worldPos.y, .radius = radius > 0.0f ? radius : 18.0f,
            .border_color = possible ? 0xFF44EE44u : 0xFFEE2222u, .color = possible ? 0x3044EE44u : 0x30EE2222u });
    }

    void GameUIManager::showAbilities(core::render::UpdateHudSelection& selection, const OwnUnits& own) {
        const auto& registry = core::data::DataRegistry::global();
        struct Shown {
            int casters { 0 };
            int onTheirOwn { 0 };
            int mp { 0 };
            const core::data::AbilityData* ability { nullptr };  // as the player has it now
        };
        std::vector<std::pair<core::type::TypeId, Shown>> abilities;
        for (const auto& weak : own) {
            const auto unit = std::dynamic_pointer_cast<core::model::Unit>(weak.lock());
            if (!unit || !unit->ability()) continue;
            auto known = std::ranges::find(abilities, unit->abilityId(), &std::pair<core::type::TypeId, Shown>::first);
            if (known == abilities.end()) known = abilities.insert(known, { unit->abilityId(), {} });
            ++known->second.casters;
            known->second.ability = unit->ability();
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
                                            abilityTooltip(*shown.ability, shown.mp, runsItself, refusal) });
            m_shownAbilities.emplace_back(id, runsItself);
        }
    }

    void GameUIManager::renderWarnings() {
        // Everybody who sees the place is warned of what comes there, friend and enemy alike.
        const auto omen = [&](const core::model::Vector2D& at, const float radius, const int ticksLeft, const int team) {
            if (team != m_world.localPlayerId() && !isSeen(at)) return;
            // A bright ring closes in on the middle once in every second.
            const float beat = static_cast<float>(ticksLeft % core::sim::kLogicTickHz) / static_cast<float>(core::sim::kLogicTickHz);
            m_renderQueue.emplace(core::render::RenderLayer::World, -3, core::render::DrawCircle {
                .cx = at.x, .cy = at.y, .radius = radius, .border_color = 0xE0E0507Au, .color = 0x50701838u });
            m_renderQueue.emplace(core::render::RenderLayer::World, -3, core::render::DrawCircle {
                .cx = at.x, .cy = at.y, .radius = std::max(4.0f, radius * beat), .border_color = 0xFFFFB0C8u, .color = 0u });
        };
        const auto ring = [this](const core::model::Vector2D& at, const float radius, const std::uint32_t color, const std::uint32_t fill) {
            m_renderQueue.emplace(core::render::RenderLayer::World, -3, core::render::DrawCircle {
                .cx = at.x, .cy = at.y, .radius = radius, .border_color = color, .color = fill });
        };
        const auto& abilities = core::data::DataRegistry::global();
        for (const auto& zone : std::as_const(m_world).zones()) {
            const auto* ability = abilities.ability(zone.ability);
            if (!ability) continue;
            if (!ability->isZone) {
                omen(zone.spot, zone.radius, zone.ticksLeft, zone.team);
            } else if (zone.team == m_world.localPlayerId() || isSeen(zone.spot)) {
                ring(zone.spot, zone.radius, ability->color, (ability->color & 0x00FFFFFFu) | 0x40000000u);
            }
        }
        // A ring in the color of the ability around everybody it is at work on, and one that closes in
        // around the one who prepares it.
        for (const auto& element : m_world.getElements()) {
            const auto* unit = dynamic_cast<const core::model::Unit*>(element.get());
            if (!unit || unit->getAction() == core::model::ActionType::Dead || !isSeen(unit->getPosition())) continue;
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
    }
}

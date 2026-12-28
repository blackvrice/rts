#include "game/game/systems/FeedbackSystem.hpp"

#include <algorithm>
#include <memory>

#include "core/model/Building.hpp"
#include "core/model/Flight.hpp"
#include "core/model/ResourceNode.hpp"
#include "core/model/Unit.hpp"
#include "core/world/GameWorld.hpp"
#include "core/world/WorldRuntimeServices.hpp"

namespace rts::core::manager {
    void FeedbackSystem::capture(world::GameWorld& world) {
        std::unordered_map<std::uint64_t, ElementSnapshot> next;
        for (const auto& element : world.getElements()) {
            auto gameElement = std::dynamic_pointer_cast<model::IGameElement>(element);
            if (!gameElement) {
                continue;
            }
            float hp = 0.0f;
            bool complete = false;
            bool isBuilding = false;
            bool isResource = false;
            int hunts = 0;
            type::TypeId kind {};
            if (const auto unit = std::dynamic_pointer_cast<model::Unit>(element)) {
                if (unit->isAbsorbed()) continue;  // it lives on in another one
                hp = unit->getHp();
                kind = unit->typeId();
                hunts = static_cast<int>(std::ranges::count_if(unit->huntMarks(), [](const auto& mark) {
                    return !mark.huntsAs.valid();
                }));
            } else if (const auto building = std::dynamic_pointer_cast<model::Building>(element)) {
                hp = building->getHp();
                complete = building->isComplete();
                isBuilding = true;
            } else if (const auto resource = std::dynamic_pointer_cast<model::ResourceNode>(element)) {
                hp = static_cast<float>(resource->remaining());
                isResource = true;
            }

            const auto eid = gameElement->entityId();
            const auto id = (static_cast<std::uint64_t>(eid.index) << 32) | eid.generation;
            const auto action = gameElement->getAction();
            if (const auto it = m_snapshots.find(id); it != m_snapshots.end()) {
                auto prev = it->second;
                // The same unit as another kind: what it has now is neither lost nor healed.
                if (kind != prev.kind) prev.hp = hp;
                // The last hit counts too. A resource only loses what is gathered from it.
                if (hp < prev.hp && !isResource) {
                    world::emitAttack(world, gameElement->getTeamId(), isBuilding, gameElement->getPosition());
                }
                if (hp < prev.hp && action != model::ActionType::Dead) {
                    world::emitSound(world, world::SoundCue::Hit,
                                     gameElement->getPosition(), 44.0f);
                    world::emitEffect(world, world::EffectType::HitSpark,
                                      model::shownPosition(*gameElement), 34.0f, 0.28f);
                }
                // Two kinds have struck together: a bigger flash than a blow alone.
                if (hunts > prev.hunts) {
                    world::emitEffect(world, world::EffectType::HitSpark,
                                      model::shownPosition(*gameElement), 76.0f, 0.45f);
                }
                // Buildings gain HP while they are built.
                if (hp > prev.hp && !isBuilding && !isResource) {
                    world::emitEffect(world, world::EffectType::Heal,
                                      model::shownPosition(*gameElement), 72.0f, 0.7f);
                }
                if (prev.action != model::ActionType::Dead &&
                    action == model::ActionType::Dead) {
                    const auto pos = gameElement->getPosition();
                    world::emitSound(world, world::SoundCue::Death, pos, 58.0f);
                    // Brief death puff only; no lingering blood/scorch decal at the spot.
                    world::emitEffect(world, world::EffectType::DeathBurst,
                                      model::shownPosition(*gameElement), 52.0f, 0.6f);
                }
                if (!prev.complete && complete) {
                    world::emitSound(world, world::SoundCue::ConstructionComplete,
                                     gameElement->getPosition(), 62.0f);
                    world::emitEffect(world, world::EffectType::ConstructionDust,
                                      gameElement->getPosition(), 82.0f, 0.75f);
                }
            }
            // Dead elements linger in the world; don't keep tracking them (the
            // death transition already fired) so they can't seed phantom feedback.
            if (action != model::ActionType::Dead) {
                next[id] = ElementSnapshot {
                    .hp = hp,
                    .complete = complete,
                    .kind = kind,
                    .hunts = hunts,
                    .action = action
                };
            }
        }
        m_snapshots.swap(next);
    }
}

#include "game/game/systems/FeedbackSystem.hpp"

#include <algorithm>
#include <cstddef>
#include <iterator>
#include <memory>

#include "core/data/DataRegistry.hpp"
#include "core/model/Building.hpp"
#include "core/model/Flight.hpp"
#include "core/model/ResourceNode.hpp"
#include "core/model/Unit.hpp"
#include "core/viewmodel/UnitViewModel.hpp"
#include "core/world/GameWorld.hpp"
#include "core/world/WorldRuntimeServices.hpp"

namespace {
    using namespace rts::core;

    // Blasts all over the picture, one after the other, then a cloud over the ruin and burnt ground.
    void emitCollapse(world::GameWorld& world, const model::Building& building) {
        const auto center = building.getPosition();
        const auto emit = [&](const world::EffectType type, const float x, const float y, const float radius,
                              const float delay, const float duration, const std::uint32_t color = 0xFFFFFFFFu) {
            world::emitEffect(world, world::ActiveEffect {
                .type = type, .position = { center.x + x, center.y + y }, .radius = radius,
                .age = -delay, .duration = duration, .color = color, .ownerId = building.getTeamId() });
        };
        using enum world::EffectType;
        // A site has nothing yet that could blow up.
        if (building.isComplete()) {
            struct Blast {
                float x, y, radius, delay;  // from the middle of a town hall, in seconds
            };
            constexpr Blast kBlasts[] {
                { 0.0f, -6.0f, 80.0f, 0.0f },   { -40.0f, -18.0f, 56.0f, 0.12f }, { 38.0f, 2.0f, 60.0f, 0.22f },
                { -20.0f, 20.0f, 52.0f, 0.34f }, { 24.0f, -26.0f, 50.0f, 0.45f }, { 4.0f, 6.0f, 72.0f, 0.6f }
            };
            constexpr int kTownHall = 4;  // size class
            const int tiles = data::DataRegistry::global().buildingOrDefault(building.typeId()).pictureSize();
            const float scale = static_cast<float>(tiles) / kTownHall;
            const auto count = std::clamp<std::size_t>(static_cast<std::size_t>(tiles) + 2, 3, std::size(kBlasts));
            for (std::size_t i = 0; i < count; ++i) {
                const auto& blast = kBlasts[i];
                emit(Explosion, blast.x * scale, blast.y * scale, blast.radius * scale, blast.delay, 0.6f);
            }
            world::emitEffect(world, world::ActiveEffect {
                .type = Ruin, .position = center, .duration = 30.0f, .ownerId = building.getTeamId(),
                .kind = building.typeId() });
            // Fainter patches around a dark middle, so that it does not look like a disc.
            emit(ScorchDecal, 0.0f, 10.0f * scale, 30.0f * scale, 0.0f, 10.0f, 0x24160DA0u);
            constexpr Blast kPatches[] { { -30.0f, 4.0f, 26.0f, 0.0f }, { 28.0f, 0.0f, 28.0f, 0.0f },
                                         { -14.0f, 26.0f, 24.0f, 0.0f }, { 20.0f, 24.0f, 22.0f, 0.0f },
                                         { -6.0f, -12.0f, 24.0f, 0.0f }, { 48.0f, 16.0f, 12.0f, 0.0f },
                                         { -52.0f, 16.0f, 10.0f, 0.0f } };
            for (const auto& patch : kPatches) {
                emit(ScorchDecal, patch.x * scale, patch.y * scale, patch.radius * scale, 0.0f, 10.0f, 0x24160D70u);
            }
        }
        const float dust = building.isComplete() ? 0.35f : 0.0f;
        emit(ConstructionDust, 0.0f, 0.0f, 92.0f, dust, 1.0f);
        emit(DeathBurst, -44.0f, 14.0f, 56.0f, dust + 0.1f, 0.9f);
        emit(DeathBurst, 44.0f, 14.0f, 56.0f, dust + 0.2f, 0.9f);
    }

    // Whoever has a picture of it falls down and lies there. The others vanish in a puff of dust.
    void emitDeath(world::GameWorld& world, const model::Unit& unit, const bool facesLeft) {
        const auto* fall = viewmodel::fallenSprite(unit.typeId(), unit.getTeamId());
        if (!fall) {
            world::emitEffect(world, world::EffectType::DeathBurst, model::shownPosition(unit), 52.0f, 0.6f);
            return;
        }
        world::emitEffect(world, world::ActiveEffect {
            .type = world::EffectType::Fallen, .position = unit.getPosition(), .duration = 8.0f,
            .ownerId = unit.getTeamId(), .kind = unit.typeId(), .facesLeft = facesLeft, .falls = unit.isFlying() });
        // What is heavy raises dust where it comes down.
        if (unit.isFlying() || unit.has(data::UnitTag::Machine)) {
            world::emitEffect(world, world::ActiveEffect {
                .type = world::EffectType::DeathBurst, .position = unit.getPosition(), .radius = 52.0f,
                .age = -viewmodel::secondsToGround(*fall), .duration = 0.6f, .ownerId = unit.getTeamId() });
        }
    }
}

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
            bool facesLeft = false;
            const auto position = gameElement->getPosition();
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
                const auto unit = std::dynamic_pointer_cast<model::Unit>(element);
                if (unit) facesLeft = viewmodel::facesLeft(*unit, position.x - prev.position.x, prev.facesLeft);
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
                    if (const auto building = std::dynamic_pointer_cast<model::Building>(element)) {
                        world::emitSound(world, world::SoundCue::Explosion, position, 82.0f, building->getTeamId());
                        emitCollapse(world, *building);
                    } else {
                        world::emitSound(world, world::SoundCue::Death, position, 58.0f);
                        if (unit) emitDeath(world, *unit, facesLeft);
                    }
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
                    .position = position,
                    .facesLeft = facesLeft,
                    .hunts = hunts,
                    .action = action
                };
            }
        }
        m_snapshots.swap(next);
    }
}

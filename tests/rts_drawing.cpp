// tests/rts_drawing.cpp
//
// Where the game draws what the rules know only by its place on the ground: what lies over what, and
// how high shots and flashes are, what turns white when it is hit, and how a
// building goes up and falls.

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <filesystem>
#include <iostream>
#include <iterator>
#include <memory>
#include <string>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

#include "core/app/MatchConfig.hpp"
#include "core/command/CommandRouterBase.hpp"
#include "core/command/LogicCommand.hpp"
#include "core/command/LogicCommandBus.hpp"
#include "core/command/UICommand.hpp"
#include "core/data/DataPaths.hpp"
#include "core/data/DataRegistry.hpp"
#include "core/manager/CameraManager.hpp"
#include "core/model/Building.hpp"
#include "core/model/Flight.hpp"
#include "core/model/PlayerSlot.hpp"
#include "core/model/Projectile.hpp"
#include "core/model/ResourceNode.hpp"
#include "core/model/Unit.hpp"
#include "core/render/RenderCommand.hpp"
#include "core/render/RenderQueue.hpp"
#include "core/sim/SimClock.hpp"
#include "core/viewmodel/BuildingViewModel.hpp"
#include "core/viewmodel/HitFlash.hpp"
#include "core/viewmodel/ProjectileViewModel.hpp"
#include "core/viewmodel/UnitViewModel.hpp"
#include "core/viewmodel/ViewSyncContext.hpp"
#include "core/world/GameWorld.hpp"
#include "core/world/WorldRuntimeServices.hpp"
#include "game/game/GameLogicManager.hpp"
#include "game/game/GameUIManager.hpp"
#include "sim/SimHarness.hpp"

namespace {
    using rts::core::model::BuildingType;
    using rts::core::model::ResourceNode;
    namespace TeamId = rts::core::model::TeamId;
    namespace command = rts::core::command;

    int g_failures = 0;

    void expect(const bool condition, const std::string& message) {
        if (!condition) {
            std::cerr << "[rts_drawing] FAIL: " << message << '\n';
            ++g_failures;
        }
    }

    std::string testMap(const char* name) {
        return (std::filesystem::path(RTS_TEST_DATA_DIR) / "maps" / name).string();
    }

    // The renderer draws from first to last, and the game emitted flashes before the units and buildings
    // that they are on: a blow against a building could not be seen.
    void testWhatLiesOverWhat() {
        namespace model = rts::core::model;
        namespace render = rts::core::render;
        namespace world_ns = rts::core::world;
        {
            render::RenderQueue queue;
            for (int i = 0; i < 200; ++i) {
                queue.emplace(render::RenderLayer::World, i % 2, render::DrawCircle { .cx = static_cast<float>(i) });
            }
            queue.sort();
            float before = -1.0f;
            bool kept = queue.commands().size() == 200;
            for (std::size_t i = 0; i < queue.commands().size(); ++i) {
                const float x = std::get<render::DrawCircle>(queue.commands()[i].data).cx;
                if (i == 100) before = -1.0f;
                kept = kept && static_cast<int>(x) % 2 == (i < 100 ? 0 : 1) && x > before;
                before = x;
            }
            expect(kept, "what is at the same height keeps its order, or units that overlap would flicker");
        }

        command::LogicCommandBus logicBus;
        command::LogicCommandRouter logicRouter;
        world_ns::GameWorld world;
        rts::core::app::MatchConfig config;
        config.recordReplay = false;
        config.enemyAiPassive = true;
        config.mapPath = testMap("sim_economy.json");
        rts::core::manager::GameLogicManager logic(logicBus, logicRouter, world, config);
        command::UICommandRouter uiRouter;
        render::RenderQueue renderQueue;
        rts::core::manager::CameraManager camera;
        camera.setViewportSize({ 1280.0f, 720.0f });
        rts::core::manager::GameUIManager ui(uiRouter, logicBus, renderQueue, world, camera);
        logic.tick(rts::core::sim::kFixedDeltaSeconds);  // the player's units look around

        // Everything at one place: a burning hall with a flag, a worker about to build on it, a shot,
        // a hit and what a siege shot leaves on the ground.
        std::shared_ptr<model::Building> hall;
        std::shared_ptr<model::Unit> worker;
        std::shared_ptr<ResourceNode> gold;
        {
            const auto lock = world.acquireWriteLock();
            for (const auto& element : world.getElements()) {
                const auto building = std::dynamic_pointer_cast<model::Building>(element);
                if (building && building->getTeamId() == world.localPlayerId()) hall = building;
                if (const auto unit = std::dynamic_pointer_cast<model::Unit>(element)) worker = unit;
                const auto node = std::dynamic_pointer_cast<ResourceNode>(element);
                if (node && node->type() == ResourceNode::ResourceType::Gold) gold = node;
            }
        }
        expect(hall && worker && gold, "the map has a hall, a worker and gold");
        if (!hall || !worker || !gold) return;
        const auto at = hall->getPosition();
        logicRouter.dispatch(command::SelectEntityCommand(worker->entityId().index, worker->entityId().generation));
        uiRouter.dispatch(command::BuildMenuSelectCommand(rts::test::buildingId("barracks")));
        uiRouter.dispatch(command::MouseMoveCommand(at - camera.position()));
        {
            const auto lock = world.acquireWriteLock();
            hall->setSelected(true);
            gold->setSelected(true);
            hall->setHp(hall->getMaxHp() * 0.2f);
            hall->setRally({ .point = at });
            // In front of the hall, whose ground ends that far from its middle.
            worker->setPosition({ at.x, at.y + hall->bodyHalfExtents().y.toFloat() + 4.0f });
            world_ns::emitEffect(world, world_ns::EffectType::HitSpark, at, 34.0f, 0.3f);
            world_ns::emitEffect(world, world_ns::EffectType::ScorchDecal, at, 26.0f, 7.0f, 0x24160D66u);
            world.spawnProjectile(std::make_shared<model::Projectile>(
                at, hall.get(), 1.0f, TeamId::Enemy, rts::core::ecs::EntityId {}, 1.0f,
                rts::core::data::WeaponType::Normal, rts::core::data::SplashRadii {}, nullptr, "unit.fae_water.blue.projectile"));
        }
        {
            const auto lock = world.acquireReadLock();
            ui.syncWithWorld();
            ui.render();
        }

        const auto& commands = renderQueue.commands();
        // Where the matching commands of the world begin and end in the queue.
        struct Span { std::ptrdiff_t first { -1 }, last { -1 }; };
        const auto spanOf = [&](const auto& matches) {
            Span span;
            for (std::size_t i = 0; i < commands.size(); ++i) {
                if (commands[i].layer != render::RenderLayer::World || !matches(commands[i].data)) continue;
                if (span.first < 0) span.first = static_cast<std::ptrdiff_t>(i);
                span.last = static_cast<std::ptrdiff_t>(i);
            }
            return span;
        };
        const auto sprite = [&](const std::string& part) {
            return spanOf([&](const auto& data) {
                const auto* drawn = std::get_if<render::DrawSprite>(&data);
                return drawn && drawn->texturePath.find(part) != std::string::npos;
            });
        };
        const auto circle = [&](const float radius) {
            return spanOf([&](const auto& data) {
                const auto* drawn = std::get_if<render::DrawCircle>(&data);
                return drawn && drawn->radius == radius;
            });
        };
        const auto rect = [&](const bool ghost) {
            return spanOf([&](const auto& data) {
                const auto* drawn = std::get_if<render::DrawRect>(&data);
                // Only the footprint is see-through, and the plate under the number of a resource, which has no border.
                return drawn && (!ghost || drawn->border_color != 0u) && ((drawn->color & 0xFF) != 0xFF) == ghost;
            });
        };
        const auto kind = [&]<typename T>(std::type_identity<T>) {
            return spanOf([](const auto& data) { return std::holds_alternative<T>(data); });
        };
        const auto& registry = rts::core::data::DataRegistry::global();
        const auto widthOf = [&](const std::string& key) { return registry.sprite(key)->displayW; };
        const float hallRing = std::clamp(widthOf(rts::core::viewmodel::buildingSpriteKey(*hall)) * 0.42f, 44.0f, 120.0f);
        // The unit stands before the hall, so its ring is drawn once more over it.
        const auto unitRing = circle(34.0f);
        expect(unitRing.last > sprite("art/effects/fire_").last && unitRing.last < sprite("art/human_citizen/").first,
               "the ring of a unit in front of a building can be seen");
        const float goldRing = widthOf("resource.gold.6") * 0.5f;
        // Not the pale one that shows where the new building goes.
        const auto hallPicture = spanOf([](const auto& data) {
            const auto* drawn = std::get_if<render::DrawSprite>(&data);
            return drawn && drawn->opacity == 1.0f && drawn->texturePath.find("art/human_buildings/") != std::string::npos;
        });
        const std::pair<const char*, Span> fromTheGroundUp[] {
            { "the water", kind(std::type_identity<render::DrawTerrain> {}) },
            { "a scorch mark", circle(26.0f) },
            { "the ring of a building", circle(hallRing) },
            { "a building", hallPicture },
            { "its fire", sprite("art/effects/fire_") },
            { "a unit", sprite("art/human_citizen/") },
            { "a shot", sprite("art/fae_shots/") },
            { "the bars of a building", rect(false) },
            { "a new site", rect(true) },
            { "a hit", sprite("art/effects/hit") },
            { "a rally flag", kind(std::type_identity<render::DrawFlag> {}) },
            { "the fog", kind(std::type_identity<render::DrawFog> {}) },
        };
        for (std::size_t i = 0; i < std::size(fromTheGroundUp); ++i) {
            const auto& [name, span] = fromTheGroundUp[i];
            expect(span.first >= 0, std::string(name) + " is drawn");
            if (i == 0) continue;
            const auto& [below, under] = fromTheGroundUp[i - 1];
            expect(under.last < span.first, std::string(name) + " lies over " + below);
        }
        expect(circle(goldRing).first >= 0 && circle(goldRing).last < sprite("terrain/gold_").first,
               "the ring of a resource does not tint its picture");
    }

    // In the rules an arrow flies from feet to feet. It was drawn there too, and so were the flashes at
    // both ends; and turned, it was stretched to a square.
    void testShotsFlyAtTheHeightOfTheBow() {
        namespace model = rts::core::model;
        namespace render = rts::core::render;
        namespace world_ns = rts::core::world;
        using rts::core::viewmodel::ProjectileViewModel;
        command::LogicCommandBus logicBus;
        command::LogicCommandRouter logicRouter;
        world_ns::GameWorld world;
        rts::core::app::MatchConfig config;
        config.recordReplay = false;
        config.enemyAiPassive = true;
        config.mapPath = testMap("sim_economy.json");
        rts::core::manager::GameLogicManager logic(logicBus, logicRouter, world, config);
        command::UICommandRouter uiRouter;
        render::RenderQueue renderQueue;
        rts::core::manager::CameraManager camera;
        camera.setViewportSize({ 1280.0f, 720.0f });
        rts::core::manager::GameUIManager ui(uiRouter, logicBus, renderQueue, world, camera);
        logic.tick(rts::core::sim::kFixedDeltaSeconds);  // the player's units look around

        std::shared_ptr<model::Unit> worker;
        std::shared_ptr<model::Building> hall;
        {
            const auto lock = world.acquireWriteLock();
            for (const auto& element : world.getElements()) {
                if (const auto unit = std::dynamic_pointer_cast<model::Unit>(element)) worker = unit;
                const auto building = std::dynamic_pointer_cast<model::Building>(element);
                if (building && building->getTeamId() == world.localPlayerId()) hall = building;
            }
        }
        expect(worker && hall, "the map has a worker and a hall");
        if (!worker || !hall) return;

        // Where the middles of the pictures with this name are.
        const auto middlesOf = [&](const std::string& texture) {
            const auto lock = world.acquireReadLock();
            ui.syncWithWorld();
            ui.render();
            std::vector<model::Vector2D> middles;
            for (const auto& item : renderQueue.commands()) {
                const auto* sprite = std::get_if<render::DrawSprite>(&item.data);
                if (sprite && sprite->texturePath == texture) {
                    middles.push_back({ sprite->x + sprite->w * 0.5f, sprite->y + sprite->h * 0.5f });
                }
            }
            return middles;
        };
        const auto near = [](const float a, const float b) { return std::abs(a - b) < 0.01f; };
        const auto above = [&](const model::Vector2D& middle, const model::Vector2D& place, const float height) {
            return near(middle.x, place.x) && near(place.y - middle.y, height);
        };
        const float kBow = ProjectileViewModel::kFlightHeight;
        expect(kBow > 30.0f && kBow < 60.0f, "the bow is at the chest of a unit");

        // A shot from the worker to the hall, down the road that arrows take in the game. Of one that
        // leaves at the height at which all of them hit, so that it flies level.
        const auto from = worker->getPosition();
        {
            const auto lock = world.acquireWriteLock();
            world.spawnProjectile(from, hall.get(), 1.0f, rts::core::data::WeaponType::Pierce, TeamId::Enemy,
                                  rts::core::ecs::EntityId {}, {}, "unit.fae_water.blue.projectile");
        }
        expect(middlesOf("art/effects/flash.png").empty(), "an arrow leaves the bow without fire");

        std::shared_ptr<model::Projectile> arrow;
        {
            const auto lock = world.acquireReadLock();
            if (!world.projectiles().empty()) arrow = world.projectiles().front();
        }
        expect(arrow != nullptr, "the arrow is on its way");
        if (!arrow) return;
        const auto& picture = *rts::core::data::DataRegistry::global().sprite("unit.fae_water.blue.projectile");
        ProjectileViewModel view(arrow);
        model::Vector2D impact {};
        int seen = 0;
        for (int tick = 1; tick < 90 && !arrow->expired(); ++tick) {
            view.update({ .tick = static_cast<rts::core::sim::TickCount>(tick), .tickAlpha = 1.0f });
            render::RenderQueue queue;
            view.buildRenderCommands(queue);
            const auto* sprite = queue.commands().size() == 1
                ? std::get_if<render::DrawSprite>(&queue.commands()[0].data) : nullptr;
            expect(sprite && above({ sprite->x + sprite->w * 0.5f, sprite->y + sprite->h * 0.5f }, arrow->position(), kBow),
                   "an arrow flies as high as the bow all the way");
            // In the middle of the box it turns around itself.
            expect(sprite && sprite->w == picture.displayW && sprite->h == picture.displayH && sprite->centered && sprite->rotation == arrow->angleDeg(),
                   "an arrow keeps its shape and points where it flies");
            ++seen;
            logic.tick(rts::core::sim::kFixedDeltaSeconds);
            impact = arrow->position();
        }
        expect(seen >= 3 && arrow->expired(), "the arrow was seen in flight and hit the hall");

        // One flash where the arrow ends, and one on the hall because it lost health.
        const auto hits = middlesOf("art/effects/hit.png");
        expect(hits.size() == 2 && above(hits[0], impact, kBow) && above(hits[1], hall->getPosition(), kBow),
               "a hit flashes on the body, not at the feet");

        // Magic has no picture of its own in the hand, so its bolt starts with a flash.
        {
            const auto lock = world.acquireWriteLock();
            world.spawnProjectile(from, hall.get(), 1.0f, rts::core::data::WeaponType::Magic, TeamId::Enemy,
                                  rts::core::ecs::EntityId {}, {}, {});
        }
        const auto shot = middlesOf("art/effects/flash.png");
        expect(shot.size() == 1 && above(shot[0], from, kBow), "a bolt flashes at the hand");

        // Dust and blasts belong to the ground.
        for (const auto& [type, texture] : { std::pair { world_ns::EffectType::DeathBurst, "art/effects/dust.png" },
                                             std::pair { world_ns::EffectType::ConstructionDust, "art/effects/dust_big.png" },
                                             std::pair { world_ns::EffectType::Explosion, "art/effects/blast_big.png" } }) {
            {
                const auto lock = world.acquireWriteLock();
                world_ns::emitEffect(world, type, from, 80.0f, 0.5f);
            }
            const auto low = middlesOf(texture);
            expect(low.size() == 1 && above(low[0], from, 0.0f), std::string(texture) + " stays on the ground");
        }
    }

    void testWhatIsHitTurnsWhite() {
        namespace model = rts::core::model;
        namespace render = rts::core::render;
        namespace viewmodel = rts::core::viewmodel;
        using viewmodel::HitFlash;
        {
            HitFlash flash;
            const auto at = [&](const rts::core::sim::TickCount tick, const float alpha, const float hp, const float maxHp = 100.0f) {
                flash.update({ .tick = tick, .tickAlpha = alpha }, hp, maxHp);
                return flash.strength();
            };
            expect(at(100, 0.0f, 50.0f) == 0.0f, "someone hurt before we saw them was not hit now");
            expect(at(101, 0.0f, 40.0f) == 1.0f, "white at once");
            const float later = at(101, 0.5f, 40.0f), next = at(102, 0.0f, 40.0f);
            expect(later < 1.0f && next < later && next > 0.0f, "it fades from frame to frame");
            expect(at(102, 0.0f, 40.0f) == next, "a pause holds it");
            expect(at(105, 0.0f, 40.0f) == 0.0f, "it is over soon");
            expect(at(120, 0.0f, 45.0f) == 0.0f, "healing is no hit");

            expect(at(140, 0.0f, 20.0f, 60.0f) == 0.0f, "a spirit that splits was not hit");
            expect(at(141, 0.0f, 19.0f, 60.0f) == 1.0f, "but it can be, right after");

            // A blow in every tick, for four seconds.
            int white = 0, flashes = 0;
            for (int i = 0; i < 120; ++i) {
                const float now = at(200 + i, 0.0f, 45.0f - static_cast<float>(i) * 0.1f);
                white += now > 0.0f;
                flashes += now == 1.0f;
            }
            expect(flashes == 10 && white == 40, "in the thick of a fight the picture stays to be seen: " +
                   std::to_string(flashes) + " flashes, " + std::to_string(white) + " white ticks");
        }

        command::LogicCommandBus bus;
        command::LogicCommandRouter router;
        rts::core::world::GameWorld world;
        rts::core::app::MatchConfig config;
        config.recordReplay = false;
        config.mapPath = testMap("sim_economy.json");
        rts::core::manager::GameLogicManager logic(bus, router, world, config);
        const auto whitenessOf = [](const viewmodel::IViewModel& view) {
            render::RenderQueue queue;
            view.buildRenderCommands(queue);
            for (const auto& item : queue.commands()) {
                if (const auto* sprite = std::get_if<render::DrawSprite>(&item.data)) return sprite->whiteness;
            }
            return -1.0f;
        };
        const auto check = [&](auto& target, auto&& view, const std::string& name) {
            view.update({ .tick = 1, .tickAlpha = 1.0f });
            expect(whitenessOf(view) == 0.0f, name + " looks as it always does");
            const auto hash = world.worldHash();
            view.update({ .tick = 2, .tickAlpha = 0.0f });
            expect(world.worldHash() == hash, name + ": the match knows nothing of it");
            target.takeDamage(20.0f, nullptr);
            view.update({ .tick = 3, .tickAlpha = 0.0f });
            const float white = whitenessOf(view);
            view.update({ .tick = 8, .tickAlpha = 0.0f });
            expect(white > 0.0f && white < 1.0f && whitenessOf(view) == 0.0f, name + " turns white and back");
            return white;
        };
        float unitWhite = 0.0f, hallWhite = 0.0f;
        for (const auto& element : world.getElements()) {
            if (const auto unit = std::dynamic_pointer_cast<model::Unit>(element); unit && unitWhite == 0.0f) {
                unitWhite = check(*unit, viewmodel::UnitViewModel(unit), "a unit");
            }
            if (const auto hall = std::dynamic_pointer_cast<model::Building>(element); hall && hallWhite == 0.0f) {
                hallWhite = check(*hall, viewmodel::BuildingViewModel(hall), "a building");
            }
        }
        expect(unitWhite > hallWhite && hallWhite > 0.0f, "a building is large and flashes less");
    }

    // What a player sees and hears of it.
    // Every building of the six races: its site for the first half of the work, then the building growing
    // up from the ground in front of it, and its ruin when it falls.
    void testBuildingsGoUp() {
        namespace model = rts::core::model;
        namespace render = rts::core::render;
        namespace viewmodel = rts::core::viewmodel;
        const auto& registry = rts::core::data::DataRegistry::global();
        const auto pictures = [](const std::shared_ptr<model::Building>& building) {
            render::RenderQueue queue;
            viewmodel::BuildingViewModel(building).buildRenderCommands(queue);
            std::vector<render::DrawSprite> drawn;
            for (const auto& item : queue.commands()) {
                if (const auto* sprite = std::get_if<render::DrawSprite>(&item.data)) drawn.push_back(*sprite);
            }
            return drawn;
        };
        std::size_t seen = 0;
        for (const auto& race : registry.races()) {
            for (const auto type : race.buildings) {
                const std::string name { type.str() };
                for (const int team : { TeamId::Player, TeamId::Enemy }) {
                    const auto* site = viewmodel::buildingStageSprite("site", type, team);
                    const auto* ruin = viewmodel::buildingStageSprite("ruin", type, team);
                    expect(site && ruin && site != ruin, name + " has a site and a ruin");
                    if (!site || !ruin) continue;
                    ++seen;
                    const auto building = std::make_shared<model::Building>(type, model::Vector2D { 500.0f, 500.0f }, team);
                    const std::string whole = pictures(building).front().texturePath;
                    building->beginConstruction(20.0f, 80.0f);
                    building->advanceConstruction(9.0f);
                    const auto early = pictures(building);
                    expect(early.size() == 1 && early[0].texturePath == site->texture, name + " is a site at first");
                    building->advanceConstruction(6.0f);  // half of the second half
                    const auto late = pictures(building);
                    expect(late.size() == 2 && late[0].texturePath == site->texture && late[1].texturePath == whole,
                           name + " then grows in front of the site");
                    if (late.size() != 2) continue;
                    const auto& wall = late[1];
                    const auto* clip = registry.sprite(viewmodel::buildingSpriteKey(*building));
                    expect(std::abs(wall.h - static_cast<float>(wall.sourceH) * 2.0f * clip->visualScale) < 0.01f &&
                           std::abs(wall.w - static_cast<float>(wall.sourceW) * 2.0f * clip->visualScale) < 0.01f,
                           name + " keeps the size of its dots");
                    expect(std::abs(wall.h - clip->displayH * 0.5f) <= 2.0f * clip->visualScale &&
                           std::abs(wall.y + wall.h - (500.0f - clip->anchorY + clip->displayH)) < 0.01f &&
                           wall.sourceY + wall.sourceH == static_cast<int>(std::lround(clip->originalH())) / 2,
                           name + " shows its lower half on the ground");
                    building->advanceConstruction(6.0f);
                    const auto done = pictures(building);
                    expect(done.size() == 1 && done[0].texturePath == whole, name + " stands alone when it is done");
                }
            }
        }
        expect(seen >= 100, "all buildings of the six races were looked at");
    }

    // Of what a race built there stays a ruin, until it sinks into the ground or someone builds on it.
    void testTheFallen() {
        namespace model = rts::core::model;
        namespace render = rts::core::render;
        namespace world_ns = rts::core::world;
        command::LogicCommandBus bus;
        command::LogicCommandRouter router;
        world_ns::GameWorld world;
        rts::core::app::MatchConfig config;
        config.recordReplay = false;
        config.enemyAiPassive = true;
        config.mapPath = testMap("sim_economy.json");
        rts::core::manager::GameLogicManager logic(bus, router, world, config);
        command::UICommandRouter uiRouter;
        render::RenderQueue queue;
        rts::core::manager::CameraManager camera;
        camera.setViewportSize({ 1280.0f, 720.0f });
        rts::core::manager::GameUIManager ui(uiRouter, bus, queue, world, camera);
        const auto add = [&](const char* id, const model::Vector2D& place) {
            const auto unit = std::make_shared<model::Unit>(rts::test::unitId(id));
            unit->setPosition(place);
            unit->setTeamId(world.localPlayerId());
            world.addElement(unit);
            return unit;
        };
        constexpr int kSecond = rts::core::sim::kLogicTickHz;
        const auto run = [&](const int ticks) {
            for (int i = 0; i < ticks; ++i) logic.tick(rts::core::sim::kFixedDeltaSeconds);
        };
        const auto fallen = [&] {
            ui.syncWithWorld();
            ui.render();
            std::vector<std::pair<render::DrawSprite, int>> sprites;
            for (const auto& item : queue.commands()) {
                const auto* sprite = std::get_if<render::DrawSprite>(&item.data);
                if (sprite && sprite->texturePath.find("_death") != std::string::npos) sprites.emplace_back(*sprite, item.zOrder);
            }
            return sprites;
        };
        const auto kill = [&](const std::shared_ptr<model::Unit>& unit) { unit->takeDamage(100000.0f, nullptr); };
        const model::Vector2D place { 1900.0f, 1900.0f };

        const auto recruit = add("human_recruit", place);
        run(3);
        recruit->moveTo({ place.x - 300.0f, place.y });
        run(kSecond / 2);
        expect(fallen().empty(), "nobody lies there while the unit lives");
        kill(recruit);
        run(2);
        auto seen = fallen();
        expect(seen.size() == 1 && seen[0].first.flipX && seen[0].first.frame <= 1, "it falls the way it looked");
        expect(world_ns::activeEffects(world).size() == 1, "without the puff of dust");
        const float stood = seen.empty() ? 0.0f : seen[0].first.y;
        run(2 * kSecond);
        seen = fallen();
        expect(seen.size() == 1 && seen[0].first.frame == 7 && seen[0].second < 0 && seen[0].first.y == stood,
               "then it lies there, below everybody who stands");
        const float whole = seen.empty() ? 0.0f : seen[0].first.h;
        run(5 * kSecond);
        seen = fallen();
        expect(seen.size() == 1 && seen[0].first.h < whole && seen[0].first.y > stood, "it sinks into the ground");
        run(kSecond);
        expect(fallen().empty(), "and is gone");

        const auto glider = add("human_glider", place);
        run(3);
        kill(glider);
        run(1);
        seen = fallen();
        const float high = seen.empty() ? 0.0f : seen[0].first.y;
        run(kSecond);
        seen = fallen();
        expect(seen.size() == 1 && seen[0].first.y - high > 50.0f && seen[0].first.y - high <= model::kFlyingAltitude,
               "a flyer comes down from its height");
        run(8 * kSecond);

        // Those of a large fight leave room for its sparks.
        std::vector<std::shared_ptr<model::Unit>> crowd;
        for (int i = 0; i < 90; ++i) crowd.push_back(add("human_recruit", { 1500.0f + 40.0f * static_cast<float>(i % 15), 1700.0f + 40.0f * static_cast<float>(i / 15) }));
        run(3);
        for (const auto& unit : crowd) kill(unit);
        run(3);
        expect(fallen().size() == 64, "no more than 64 lie there at once");
        for (int i = 0; i < 400; ++i) world_ns::emitEffect(world, world_ns::EffectType::HitSpark, place, 34.0f, 0.3f);
        expect(fallen().size() == 64, "and sparks do not clear them away");
    }

    void testRuins() {
        namespace model = rts::core::model;
        namespace render = rts::core::render;
        namespace world_ns = rts::core::world;
        command::LogicCommandBus bus;
        command::LogicCommandRouter router;
        world_ns::GameWorld world;
        rts::core::app::MatchConfig config;
        config.recordReplay = false;
        config.enemyAiPassive = true;
        config.mapPath = testMap("sim_economy.json");
        rts::core::manager::GameLogicManager logic(bus, router, world, config);
        command::UICommandRouter uiRouter;
        render::RenderQueue queue;
        rts::core::manager::CameraManager camera;
        camera.setViewportSize({ 1280.0f, 720.0f });
        rts::core::manager::GameUIManager ui(uiRouter, bus, queue, world, camera);
        const auto add = [&](const model::Vector2D& place) {
            const auto building = std::make_shared<model::Building>(
                rts::test::buildingId("human_capital"), place, world.localPlayerId());
            world.addElement(building);
            return building;
        };
        const auto run = [&](const int ticks) {
            for (int i = 0; i < ticks; ++i) logic.tick(rts::core::sim::kFixedDeltaSeconds);
        };
        const auto ruinHeight = [&] {
            ui.syncWithWorld();
            ui.render();
            float height = 0.0f;
            for (const auto& item : queue.commands()) {
                const auto* sprite = std::get_if<render::DrawSprite>(&item.data);
                if (sprite && sprite->texturePath.find("_ruin_") != std::string::npos) height = std::max(height, sprite->h);
            }
            return height;
        };
        const model::Vector2D place { 1900.0f, 1900.0f };
        const auto first = add(place);
        run(3);
        expect(ruinHeight() == 0.0f, "nothing lies there while it stands");
        first->takeDamage(100000.0f, nullptr);
        run(3);
        const float whole = ruinHeight();
        expect(whole > 0.0f, "a ruin stays where it fell");
        for (int i = 0; i < 400; ++i) world_ns::emitEffect(world, world_ns::EffectType::HitSpark, place, 34.0f, 0.3f);
        expect(ruinHeight() == whole && world_ns::activeEffects(world).size() < 400, "the sparks of a large fight do not clear it away");
        constexpr int kSecond = rts::core::sim::kLogicTickHz;
        run(20 * kSecond);
        expect(ruinHeight() == whole, "it lies there for a while");
        run(8 * kSecond + kSecond / 2);
        const float sinking = ruinHeight();
        expect(sinking > 0.0f && sinking < whole, "then it sinks");
        run(3 * kSecond);
        expect(ruinHeight() == 0.0f, "and is gone");

        const auto second = add(place);
        run(3);
        second->takeDamage(100000.0f, nullptr);
        run(3);
        expect(ruinHeight() == whole, "the next one leaves a ruin too");
        add(place);
        run(3);
        expect(ruinHeight() == 0.0f, "a new building hides it");
    }

    void testBuildingsFall() {
        namespace model = rts::core::model;
        namespace render = rts::core::render;
        namespace world_ns = rts::core::world;
        struct Seen {
            std::vector<std::size_t> blasts;  // on the screen, frame by frame
            std::size_t dust { 0 };           // the most at once
            int sounds { 0 };
            std::uint32_t ground { 0 };       // the burn mark, 0xAARRGGBB
            float widest { 0.0f };            // from the middle of the building
            bool cleared { false };
            std::size_t most() const { return *std::ranges::max_element(blasts); }
        };
        const auto fall = [](const int owner, const BuildingType type, const bool complete, const bool witness) {
            command::LogicCommandBus bus;
            command::LogicCommandRouter router;
            world_ns::GameWorld world;
            rts::core::app::MatchConfig config;
            config.recordReplay = false;
            config.enemyAiPassive = true;
            config.mapPath = testMap("sim_economy.json");
            rts::core::manager::GameLogicManager logic(bus, router, world, config);
            command::UICommandRouter uiRouter;
            render::RenderQueue queue;
            rts::core::manager::CameraManager camera;
            camera.setViewportSize({ 1280.0f, 720.0f });
            rts::core::manager::GameUIManager ui(uiRouter, bus, queue, world, camera);
            model::Vector2D eye {};
            for (const auto& element : world.getElements()) {
                if (const auto unit = std::dynamic_pointer_cast<model::Unit>(element);
                    unit && unit->getTeamId() == world.localPlayerId()) eye = unit->getPosition();
            }
            const model::Vector2D place = witness ? model::Vector2D { eye.x + 60.0f, eye.y } : model::Vector2D { 1900.0f, 1900.0f };
            const auto building = std::make_shared<model::Building>(type, place, owner);
            if (!complete) building->beginConstruction(20.0f, 80.0f);
            world.addElement(building);

            Seen seen;
            const auto look = [&] {
                ui.syncWithWorld();
                ui.render();
                std::size_t blasts = 0, dust = 0;
                seen.cleared = true;
                for (const auto& item : queue.commands()) {
                    if (const auto* sprite = std::get_if<render::DrawSprite>(&item.data)) {
                        const bool blast = sprite->texturePath.starts_with("art/effects/blast");
                        blasts += blast;
                        dust += sprite->texturePath.starts_with("art/effects/dust");
                        if (blast) seen.widest = std::max(seen.widest, std::abs(sprite->x + sprite->w * 0.5f - place.x));
                    }
                    if (const auto* circle = std::get_if<render::DrawCircle>(&item.data);
                        circle && std::abs(circle->cx - place.x) < 1.0f) {
                        if (!seen.ground) seen.ground = circle->color;
                        seen.cleared = false;
                    }
                    if (const auto* sound = std::get_if<render::PlaySound>(&item.data)) seen.sounds += sound->cue == "explosion";
                }
                seen.blasts.push_back(blasts);
                seen.dust = std::max(seen.dust, dust);
                seen.cleared = seen.cleared && blasts == 0 && dust == 0;
            };
            for (int i = 0; i < 3; ++i) logic.tick(rts::core::sim::kFixedDeltaSeconds);
            look();
            expect(seen.blasts.back() == 0 && seen.sounds == 0, "it stands");
            building->takeDamage(100000.0f, nullptr);
            for (int i = 0; i < 330; ++i) {
                logic.tick(rts::core::sim::kFixedDeltaSeconds);
                if (i < 60 || i > 320) look();
            }
            return seen;
        };

        const auto hall = fall(TeamId::Enemy, BuildingType::TownHall, true, true);
        expect(hall.blasts[1] == 1 && hall.most() >= 3, "blasts one after the other: " + std::to_string(hall.most()));
        expect(hall.dust == 3 && hall.sounds == 1, "in a cloud, with one bang");
        expect((hall.ground >> 24) > 0x90 && (hall.ground & 0xFFFFFFu) == 0x24160Du, "it leaves dark burnt ground");
        expect(hall.cleared, "and in the end nothing");
        const auto barracks = fall(TeamId::Enemy, BuildingType::Barracks, true, true);
        expect(barracks.most() >= 2 && barracks.widest < hall.widest && hall.widest < 64.0f, "a smaller one in a smaller place");
        const auto site = fall(TeamId::Enemy, BuildingType::Barracks, false, true);
        expect(site.most() == 0 && site.ground == 0 && site.dust == 3, "a site only leaves dust");

        const auto far = fall(TeamId::Enemy, BuildingType::Barracks, true, false);
        expect(far.most() == 0 && far.dust == 0 && far.sounds == 0, "nothing is told of what falls out of sight");
        const auto own = fall(TeamId::Player, BuildingType::Barracks, true, false);
        expect(own.most() >= 2 && own.sounds == 1, "but a player notices the loss of a building with nobody near");
    }
}

int main() {
    if (!rts::core::data::DataRegistry::global().loadFromDirectory(rts::core::data::DataRoot)) {
        std::cerr << "[rts_drawing] FAIL: the game data does not load\n";
        return 1;
    }
    testBuildingsGoUp();
    testRuins();
    testTheFallen();
    rts::test::loadOldRaces();
    testWhatLiesOverWhat();
    testShotsFlyAtTheHeightOfTheBow();
    testWhatIsHitTurnsWhite();
    testBuildingsFall();

    if (g_failures != 0) {
        std::cerr << "[rts_drawing] " << g_failures << " check(s) failed\n";
        return 1;
    }
    std::cout << "[rts_drawing] all checks passed\n";
    return 0;
}

// tests/rts_research.cpp
//
// Research (docs/19 chapter 4.6 to 4.8, ADR-0031): what a step asks for, what comes back of its price and
// when, what each line does and to whom, and that saves and replays go on the same.

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <map>
#include <memory>
#include <string>
#include <utility>
#include <variant>
#include <vector>

#include <nlohmann/json.hpp>

#include "core/command/CommandRouterBase.hpp"
#include "core/data/DataPaths.hpp"
#include "core/manager/CameraManager.hpp"
#include "core/render/RenderCommand.hpp"
#include "core/render/RenderQueue.hpp"
#include "core/sim/Fixed.hpp"
#include "game/game/CommandTooltip.hpp"
#include "game/game/GameUIManager.hpp"
#include "game/game/systems/GameplayQueries.hpp"
#include "game/game/systems/ResearchSystem.hpp"
#include "sim/SimHarness.hpp"

namespace {
    using nlohmann::json;
    using rts::core::manager::ResearchSystem;
    using rts::core::model::Building;
    using rts::core::model::Unit;
    using rts::core::model::Vector2D;
    using rts::core::type::TypeId;
    using rts::core::world::RefusalReason;
    using rts::test::buildingId;
    using rts::test::SimHarness;
    using rts::test::unitId;
    namespace TeamId = rts::core::model::TeamId;
    namespace command = rts::core::command;
    using UnitPtr = std::shared_ptr<Unit>;
    using BuildingPtr = std::shared_ptr<Building>;

    int g_failures = 0;
    std::filesystem::path g_dir;

    void expect(const bool condition, const std::string& message) {
        if (!condition) {
            std::cerr << "[rts_research] FAIL: " << message << '\n';
            ++g_failures;
        }
    }
    bool near(const float a, const float b) { return std::abs(a - b) < 0.01f; }

    rts::core::data::DataRegistry& registry() { return rts::core::data::DataRegistry::global(); }
    TypeId id(const std::string& name) { return TypeId::intern(name); }

    rts::core::app::MatchConfig match(const std::string& race, const bool aiPassive, const json& more = json::array()) {
        json map { { "width", 160 }, { "height", 160 }, { "tileSize", 16 },
                         { "startResources", { { "player", { { "gold", 5000 }, { "mana", 5000 } } },
                                               { "enemy", { { "gold", 5000 }, { "mana", 5000 } } } } },
                         { "buildings", { { { "start_role", "main_building" }, { "team", "player" }, { "x", 320 }, { "y", 320 } },
                                          { { "start_role", "main_building" }, { "team", "enemy" }, { "x", 2300 }, { "y", 2300 } } } },
                         { "units", json::array() }, { "resources", json::array() } };
        for (const auto& building : more) map["buildings"].push_back(building);
        rts::core::app::MatchConfig config;
        config.mapPath = (g_dir / "research.json").string();
        std::ofstream(config.mapPath) << map.dump();
        config.enemyAiPassive = aiPassive;
        config.recordReplay = false;
        config.saveDirectory = g_dir.string();
        config.races[TeamId::Player] = id(race);
        config.races[TeamId::Enemy] = id(race);
        return config;
    }

    struct Scene {
        // Only what the match begins with can finish what it works on: `standing`, in the order of the list.
        explicit Scene(const std::string& race = "human", const bool aiPassive = true, const std::vector<std::string>& standing = {})
            : sim(match(race, aiPassive, placed(standing))) {}

        static json placed(const std::vector<std::string>& standing) {
            json list = json::array();
            for (const auto& name : standing) list.push_back({ { "type", name }, { "team", "player" }, { "x", 700 + 200 * list.size() }, { "y", 320 } });
            return list;
        }
        std::vector<BuildingPtr> own(const std::string& name) {
            const auto lock = sim.world().acquireReadLock();
            return sim.buildings(TeamId::Player, buildingId(name));
        }

        UnitPtr unit(const std::string& name, const Vector2D& at, const int team = TeamId::Player) {
            const auto lock = sim.world().acquireWriteLock();
            auto made = std::make_shared<Unit>(unitId(name));
            made->setPosition(at);
            made->setTeamId(team);
            made->holdPosition();
            sim.world().addElement(made);
            return made;
        }
        BuildingPtr building(const std::string& name, const Vector2D& at, const int team = TeamId::Player) {
            const auto lock = sim.world().acquireWriteLock();
            auto made = std::make_shared<Building>(buildingId(name), at, team);
            sim.world().addElement(made);
            return made;
        }
        void change(const std::function<void()>& what) {
            const auto lock = sim.world().acquireWriteLock();
            what();
        }
        // As a player who has it already.
        void finish(const std::string& line, const int steps = 1, const int team = TeamId::Player) {
            change([&] {
                for (int i = 1; i <= steps; ++i) {
                    ResearchSystem::finish(sim.world(), {}, team, id(line + "." + std::to_string(i)));
                }
            });
            sim.tick();
        }
        void order(const BuildingPtr& at, const std::string& what) {
            sim.select(at->entityId());
            sim.send(command::TrainUnitCommand(-1, id(what)));
        }
        void cancel(const BuildingPtr& at) {
            sim.select(at->entityId());
            sim.send(command::CancelProductionCommand(-1));
        }
        RefusalReason refusal(const BuildingPtr& at, const std::string& line) {
            const auto lock = sim.world().acquireReadLock();
            return ResearchSystem::refusal(sim.world(), *at, id(line)).reason;
        }
        std::pair<int, int> money(const int team = TeamId::Player) {
            const auto lock = sim.world().acquireReadLock();
            const auto& have = sim.economy(team);
            return { have.gold, have.mana };
        }
        void setMoney(const int gold, const int mana) {
            change([&] {
                auto have = sim.world().playerResources(TeamId::Player);
                have.gold = gold;
                have.mana = mana;
                sim.world().setPlayerResources(TeamId::Player, have);
            });
        }
        std::size_t done(const int team = TeamId::Player) {
            const auto lock = sim.world().acquireReadLock();
            return std::as_const(sim.world()).research(team).done.size();
        }

        SimHarness sim;
    };

    float hit(const UnitPtr& on, const float amount, const rts::core::data::HitKind& kind = { .aimed = true }) {
        const float before = on->getHp();
        on->sufferDamage(amount, nullptr, kind);
        return before - on->getHp();
    }

    // Every race has the same: 15 steps of combat, 6 for its abilities and 4 of training.
    void testWhatThereIs() {
        for (const auto& race : registry().races()) {
            std::map<int, int> steps;  // by how many of its units a line needs
            int all = 0, buildings = 0, gold = 0;
            for (const auto at : race.buildings) {
                const auto& lines = registry().buildingOrDefault(at).research;
                buildings += lines.empty() ? 0 : 1;
                for (const auto line : lines) {
                    for (const auto step : registry().researchLine(line)->steps) {
                        ++all;
                        gold += registry().researchStep(step)->cost.gold;
                        expect(registry().researchStep(step)->line == line, "a step knows its line");
                    }
                }
            }
            const std::string name { race.typeId.str() };
            expect(all == 25, name + " has 25 steps, not " + std::to_string(all));
            expect((buildings == 3 || buildings == 4) && gold > 0, name + " researches in three or four buildings");
        }
        expect(!registry().unit(id("melee_attack")) && !registry().researchLine(id("human_knight")) && !registry().researchLine({}),
               "research and units are not mixed up");
    }

    void testOneStepAfterTheOther() {
        Scene scene("human", true, { "human_smithy", "human_smithy" });
        const auto smithy = scene.own("human_smithy").at(0), other = scene.own("human_smithy").at(1);
        const auto before = scene.money();
        scene.order(smithy, "melee_attack");
        expect(smithy->trainQueueSize() == 1 && smithy->trainQueueAt(0) == id("melee_attack.1") && smithy->isResearching(),
               "an order for the line begins its first step");
        expect(scene.money() == std::pair(before.first - 100, before.second - 50), "and it is paid at once");
        expect(scene.refusal(smithy, "melee_attack") == RefusalReason::ResearchUnderWay &&
               scene.refusal(other, "melee_attack") == RefusalReason::ResearchUnderWay,
               "nothing of the line can be begun a second time, here or elsewhere");
        const auto paid = scene.money();
        scene.order(other, "melee_attack");
        expect(other->trainQueueSize() == 0 && scene.money() == paid, "and such an order costs nothing");
        scene.order(other, "ground_defense");
        scene.order(smithy, "ranged_attack");
        expect(other->trainQueueSize() == 1 && smithy->trainQueueSize() == 2, "but other lines can go on");
        expect(scene.refusal(smithy, "deep_mana") == RefusalReason::NotTrainedHere, "that is not for a smithy");

        scene.sim.tick(SimHarness::secondsToTicks(30.0f) - 2);
        expect(scene.done() == 0, "it takes its 30 seconds");
        scene.sim.tick(4);
        expect(scene.done() == 2 && smithy->trainQueueSize() == 1, "and then it is done");
        scene.order(other, "melee_attack");
        expect(other->trainQueueSize() == 1 && other->trainQueueAt(0) == id("melee_attack.2"), "the next step can be done elsewhere");
        scene.finish("melee_attack", 3);
        scene.change([&] { other->takeResearch(); });
        expect(scene.refusal(other, "melee_attack") == RefusalReason::ResearchDone, "after the third nothing is left");

        // Its supply is not touched, and a building that is not done researches nothing.
        scene.change([&] { smithy->beginConstruction(20.0f, 80.0f); });
        expect(scene.refusal(smithy, "air_attack") == RefusalReason::UnderConstruction, "nothing in a site");
        scene.setMoney(99, 5000);
        expect(scene.refusal(other, "air_attack") == RefusalReason::NotEnoughResources, "one gold short");
        scene.setMoney(100, 50);
        expect(scene.refusal(other, "air_attack") == RefusalReason::None, "exactly enough");
        scene.setMoney(5000, 5000);
        scene.order(other, "melee_attack");
        for (const auto* line : { "air_attack", "air_defense", "ranged_attack" }) scene.order(other, line);
        expect(scene.refusal(other, "ground_defense") == RefusalReason::None, "while there is room in the queue");
    }

    void testWhatItIsForHasToBePossible() {
        Scene scene;
        const auto post = scene.building("human_post", { 900, 320 });
        const auto spire = scene.building("human_spire", { 1100, 320 });
        expect(scene.refusal(post, "human_knight_drill") == RefusalReason::MissingBuilding, "no knight without a smithy");
        expect(scene.refusal(spire, "command_drill") == RefusalReason::MissingBuilding &&
               scene.refusal(spire, "deep_mana") == RefusalReason::MissingBuilding, "so nobody casts either");
        const auto smithy = scene.building("human_smithy", { 700, 320 });
        expect(scene.refusal(post, "human_knight_drill") == RefusalReason::None &&
               scene.refusal(spire, "command_drill") == RefusalReason::None &&
               scene.refusal(spire, "deep_mana") == RefusalReason::None, "with it all is open");
        expect(scene.refusal(spire, "seal_etching") == RefusalReason::MissingBuilding, "but not what is for a mage");
        // A fight's lines ask for nobody.
        expect(scene.refusal(smithy, "air_attack") == RefusalReason::None, "stronger blows need nobody");
    }

    void testCalledOff() {
        Scene scene;
        const auto smithy = scene.building("human_smithy", { 700, 320 });
        const auto before = scene.money();
        scene.order(smithy, "melee_attack");
        scene.sim.tick(300);
        scene.cancel(smithy);
        expect(scene.money() == std::pair(before.first - 25, before.second - 13), "three quarters come back, each rounded down");
        scene.cancel(smithy);
        expect(scene.money() == std::pair(before.first - 25, before.second - 13), "once");
        expect(scene.refusal(smithy, "melee_attack") == RefusalReason::None, "and the step is free again");
        scene.order(smithy, "melee_attack");
        expect(near(smithy->trainProgress(), 0.0f), "from its beginning");
    }

    void testFallenBuilding() {
        Scene scene;
        const auto smithy = scene.building("human_smithy", { 700, 320 });
        const auto before = scene.money();
        scene.order(smithy, "melee_attack");
        scene.order(smithy, "ranged_attack");
        scene.sim.tick(60);
        scene.change([&] { smithy->takeDamage(100000.0f, nullptr); });
        scene.sim.tick(1);
        // 75 of 100 gold and 37 of 50 mana, for the one under way and for the one that waited.
        const std::pair wanted { before.first - 50, before.second - 26 };
        expect(scene.money() == wanted, "both come back when the smithy falls");
        scene.sim.tick(120);
        expect(scene.money() == wanted, "but only once");
        const auto second = scene.building("human_smithy", { 900, 320 });
        expect(scene.refusal(second, "melee_attack") == RefusalReason::None, "and both can be begun again");

        // Finished research stays without the building.
        const auto swords = scene.unit("human_shield", { 1000, 1000 });
        scene.finish("melee_attack", 1);
        const float damage = swords->researchedDamage();
        scene.change([&] { second->takeDamage(100000.0f, nullptr); });
        scene.sim.tick(60);
        expect(damage > 0.0f && near(swords->researchedDamage(), damage), "what is done stays when the smithies are gone");
    }

    void testCombatLines() {
        Scene scene;
        const auto shield = scene.unit("human_shield", { 1000, 1000 });
        const auto worker = scene.unit("human_citizen", { 1000, 1100 });
        const auto glider = scene.unit("human_glider", { 1000, 1200 });
        const auto thrower = scene.unit("human_javelineer", { 1000, 1300 });
        const auto foe = scene.unit("human_shield", { 1400, 1000 }, TeamId::Enemy);
        const auto echo = scene.unit("undead_echo", { 1000, 1400 });
        const float before = hit(shield, 40), flying = hit(glider, 40), working = hit(worker, 20), called = hit(echo, 20);
        const float usual = registry().unitOrDefault(shield->typeId()).attackDamage;
        scene.finish("melee_attack", 3);
        expect(near(shield->researchedDamage(), usual * 0.15f), "three steps are 15 percent of the usual damage");
        expect(near(thrower->researchedDamage(), 0.0f) && near(foe->researchedDamage(), 0.0f), "not for those who throw, nor for the enemy");
        expect(near(worker->researchedDamage(), 0.0f), "nor for workers");
        scene.finish("ranged_attack", 1);
        expect(near(thrower->researchedDamage(), registry().unitOrDefault(thrower->typeId()).attackDamage * 0.05f), "they have a line of their own");

        scene.finish("ground_defense", 3);
        scene.change([&] {
            shield->setHp(shield->getMaxHp());
            expect(near(hit(shield, 40), before * 0.88f), "12 percent less past the armor");
            expect(near(hit(shield, 40, { .skill = true }), before), "but nothing off what an ability does");
            expect(near(hit(worker, 20), working) && near(hit(echo, 20), called), "nor for workers and those who were raised");
            expect(near(hit(glider, 40), flying), "nor for those in the air");
        });
        scene.finish("air_defense", 1);
        scene.change([&] { expect(near(hit(glider, 40), flying * 0.96f), "who have their own line"); });

        // A newcomer has it from its first tick on.
        const auto late = scene.unit("human_shield", { 1200, 1000 });
        scene.sim.tick();
        expect(near(late->researchedDamage(), usual * 0.15f), "a new unit has it too");
        const auto knight = scene.unit("human_knight", { 1300, 1300 });
        const float speed = knight->getMoveSpeed();
        scene.finish("human_knight_drill", 2);
        expect(near(knight->getMoveSpeed(), speed * 1.1f), "two steps of training are ten percent of speed");
    }

    // Every ability, as its caster has it after the research, next to the data.
    void testAbilityLines() {
        Scene scene;
        const auto knight = scene.unit("human_knight", { 1000, 1000 });
        const auto mage = scene.unit("human_mage", { 1000, 1200 });
        const auto plain = *registry().ability(id("battle_cry"));
        scene.finish("deep_mana", 3);
        expect(knight->ability()->mpMost == plain.mpMost + 30 && near(knight->ability()->radius, plain.radius), "30 more MP at most");
        scene.finish("command_drill");
        expect(near(knight->ability()->radius, plain.radius + 25) && knight->ability()->mpMost == plain.mpMost + 30, "and a cry that carries farther");
        expect(near(mage->ability()->reach, registry().ability(id("mana_seal"))->reach), "which is nothing to a mage");
        scene.finish("seal_etching");
        expect(near(mage->ability()->reach, registry().ability(id("mana_seal"))->reach + 20), "who has a line for it");
        expect(near(registry().ability(id("battle_cry"))->radius, plain.radius), "the data stays as it was");
        const int mp = knight->mp();
        scene.sim.tick(5000);
        expect(mp <= plain.mpMost && knight->mp() == plain.mpMost + 30, "it fills up to the new end");

        int changed = 0;
        for (const auto line : registry().researchLineIds()) {
            const auto& data = *registry().researchLine(line);
            if (!data.ability.valid()) continue;
            Scene one;
            UnitPtr unit;
            for (const auto kind : registry().unitTypeIds()) {
                if (registry().unitOrDefault(kind).ability == data.ability) unit = one.unit(std::string { kind.str() }, { 1000, 1000 });
            }
            one.finish(std::string { line.str() });
            const auto& usual = *registry().ability(data.ability);
            const auto& now = *unit->ability();
            const auto& by = data.change;
            expect(now.mpCost == usual.mpCost + by.mpCost && now.mpCost > 0 && near(now.reach, usual.reach + by.reach) &&
                   near(now.radius, usual.radius + by.radius) && near(now.seconds, usual.seconds + by.seconds) &&
                   near(now.windupSeconds, usual.windupSeconds + by.windupSeconds) && now.windupSeconds > 0.0f &&
                   near(now.effect.shield, usual.effect.shield + by.shield) && near(now.idleSeconds, by.idleSeconds),
                   std::string { line.str() } + " changes what it says");
            // Added up in 1/65536, not in floats: exactly the same on every machine.
            const auto sum = [](const float a, const float b) { return rts::core::sim::Fixed::fromFloat(a) + rts::core::sim::Fixed::fromFloat(b); };
            const auto isExact = [&sum](const float value, const float a, const float b) {
                return rts::core::sim::Fixed::fromFloat(value) == sum(a, b) && (b == 0.0f || value == sum(a, b).toFloat());
            };
            expect(isExact(now.reach, usual.reach, by.reach) && isExact(now.radius, usual.radius, by.radius) &&
                   isExact(now.seconds, usual.seconds, by.seconds) && isExact(now.windupSeconds, usual.windupSeconds, by.windupSeconds) &&
                   isExact(now.effect.shield, usual.effect.shield, by.shield) && isExact(now.idleSeconds, usual.idleSeconds, by.idleSeconds),
                   std::string { line.str() } + " is added up in fixed point");
            // What it changes has to be something that the ability has.
            expect((by.reach == 0 || usual.reach > 0) && (by.radius == 0 || usual.radius > 0) && (by.seconds == 0 || usual.seconds > 0) &&
                   (by.shield == 0 || usual.effect.shield > 0) && (by.idleSeconds == 0 || usual.afterSeconds > by.idleSeconds),
                   std::string { line.str() } + " changes something that is there");
            ++changed;
        }
        expect(changed == 18, "each of the 18 abilities has a line");
    }

    // What is there already stays as it was cast.
    void testNothingChangesWhatWasCast() {
        Scene scene("monster");
        const auto spider = scene.unit("monster_spider", { 1000, 1000 });
        scene.sim.tick();  // until then it sees nothing
        const float radius = registry().ability(id("web_field"))->radius;
        const auto cast = [&](const Vector2D& at) {
            scene.change([&] { spider->setMp(spider->ability()->mpMost); });
            scene.sim.select(spider->entityId());
            scene.sim.send(command::UseAbilityCommand(id("web_field"), at));
            scene.sim.tickUntil([&] { return !spider->isCasting(); }, 60);
        };
        cast({ 1100, 1000 });
        scene.finish("sticky_glands");
        expect(scene.sim.world().zones().size() == 1 && near(scene.sim.world().zones().front().radius, radius), "the old web is no wider");
        scene.sim.tickUntil([&] { return spider->cast().restTicks == 0; }, 3000);
        cast({ 1100, 1000 });
        expect(!scene.sim.world().zones().empty() && near(scene.sim.world().zones().back().radius, radius + 15), "a new one is");

        // The cooling pipes: a second less of standing still, but the same time until the next.
        const auto rest = [](const bool researched) {
            Scene forge("dwarf");
            const auto& data = *registry().ability(id("overload"));
            UnitPtr gun;
            for (const auto kind : registry().unitTypeIds()) {
                if (registry().unitOrDefault(kind).ability == data.typeId) gun = forge.unit(std::string { kind.str() }, { 1000, 1000 });
            }
            if (researched) forge.finish("cooling_pipes");
            forge.change([&] { gun->receive(*gun->ability()); });
            int still = 0, whole = 0;
            for (int i = 0; i < 900; ++i) {
                forge.sim.tick();
                still += gun->isDisarmed() ? 1 : 0;
                whole += gun->effects().empty() ? 0 : 1;
            }
            return std::pair { still, whole };
        };
        const auto [still, whole] = rest(false);
        const auto [less, same] = rest(true);
        expect(still > 30 && less == still - 30, "cooler pipes stand still for a second less: " + std::to_string(still) + ", " + std::to_string(less));
        expect(whole == same, "and lock for the same time");
    }

    void testButtons() {
        for (const auto line : registry().researchLineIds()) {
            for (const auto step : registry().researchLine(line)->steps) {
                const rts::core::world::GameWorld world;
                const auto tip = rts::core::manager::researchTooltip(world, TeamId::Player, *registry().researchStep(step), {});
                std::string words = tip.title;
                for (const auto& item : tip.lines) words += item.text;
                expect(words.find('{') == std::string::npos && words.find("research.") == std::string::npos, "the words of " + words);
            }
        }
        expect(rts::core::manager::researchName(*registry().researchStep(id("melee_attack.2"))).ends_with(" 2"), "the step is in the name");
        expect(!rts::core::manager::researchName(*registry().researchStep(id("command_drill.1"))).ends_with(" 1"), "unless there is only one");

        Scene scene;
        const auto smithy = scene.building("human_smithy", { 700, 320 });
        command::LogicCommandBus bus;
        command::UICommandRouter router;
        rts::core::render::RenderQueue queue;
        rts::core::manager::CameraManager camera;
        rts::core::manager::GameUIManager ui(router, bus, queue, scene.sim.world(), camera);
        const auto shown = [&] {
            const auto lock = scene.sim.world().acquireReadLock();
            ui.syncWithWorld();
            ui.render();
            rts::core::render::UpdateHudSelection selection;
            for (const auto& item : queue.commands()) {
                if (const auto* update = std::get_if<rts::core::render::UpdateHudSelection>(&item.data)) selection = *update;
            }
            return selection;
        };
        scene.sim.select(smithy->entityId());
        auto card = shown();
        expect(card.hasQueue && card.researchOptions.size() == 5 && !card.researchOptions[0].locked, "a smithy offers its five lines");
        scene.order(smithy, "melee_attack");
        card = shown();
        expect(card.researching && card.trainQueueCount == 1 && card.researchOptions[0].locked && !card.researchOptions[1].locked,
               "the one under way is locked");
        expect(card.trainQueue[0].iconKey == "command.research.melee_attack", "and its picture is in the queue");
        scene.finish("melee_attack", 3);
        card = shown();
        expect(card.researchOptions[0].locked && card.researchOptions[0].tooltip.costs.empty(), "what is all done has no price");
    }

    void testSavesAndReplays() {
        const auto play = [](const int savedAt) {
            Scene scene("dwarf", true, { "dwarf_rune_forge", "dwarf_engineering_lab", "dwarf_foundry", "dwarf_refit_bay" });
            std::vector<UnitPtr> fighters;
            for (const auto* name : { "dwarf_rune_golem", "dwarf_howitzer", "dwarf_surveyor" }) {
                for (const int team : { TeamId::Player, TeamId::Enemy }) {
                    fighters.push_back(scene.unit(name, { team == TeamId::Player ? 1000.0f : 1200.0f, 900.0f + 60.0f * static_cast<float>(fighters.size() / 2) }, team));
                }
            }
            scene.change([&] { for (const auto& one : fighters) if (one->ability()) one->setMp(one->ability()->mpMost); });
            scene.sim.tick();
            for (int tick = 0; tick < 2000; ++tick) {
                const auto now = [&](const char* name) { return scene.own(name).at(0); };
                if (tick == 5) { scene.order(now("dwarf_rune_forge"), "melee_attack"); scene.order(now("dwarf_rune_forge"), "ground_defense"); }
                if (tick == 9) { scene.order(now("dwarf_engineering_lab"), "deep_mana"); scene.order(now("dwarf_engineering_lab"), "double_runes"); }
                if (tick == 40) scene.cancel(now("dwarf_engineering_lab"));
                if (tick == 950) scene.order(now("dwarf_engineering_lab"), "cooling_pipes");
                if (tick == savedAt) {
                    const auto early = scene.sim.worldHash();
                    scene.sim.send(command::SaveGameCommand());
                    scene.sim.send(command::LoadGameCommand());
                    expect(scene.sim.worldHash() == early, "loaded at tick " + std::to_string(savedAt) + ", the match is the saved one");
                }
                scene.sim.tick();
            }
            expect(scene.done() >= 2, "something was researched");
            return scene.sim.worldHash();
        };
        const auto straight = play(-1);
        for (const int at : { 3, 30, 60, 760, 904, 1500, 1900 }) {
            expect(play(at) == straight, "saved at tick " + std::to_string(at) + ", the match goes on the same");
        }

        SimHarness sim(match("human", true, Scene::placed({ "human_smithy" })));
        sim.send(command::ToggleRecordCommand());
        const auto smithy = [&] {
            const auto lock = sim.world().acquireReadLock();
            return sim.buildings(TeamId::Player, buildingId("human_smithy")).front()->entityId();
        }();
        sim.select(smithy);
        for (const auto* line : { "melee_attack", "ground_defense" }) sim.send(command::TrainUnitCommand(-1, id(line)));
        sim.tick(100);
        sim.send(command::CancelProductionCommand(-1));
        sim.tick(900);
        const auto recorded = sim.worldHash();
        expect(std::as_const(sim.world()).research(TeamId::Player).has(id("melee_attack.1")), "the recorded match has a finished step");
        sim.send(command::ToggleRecordCommand());
        sim.send(command::PlayReplayCommand());
        sim.tick(1000);
        expect(sim.worldHash() == recorded, "a replay researches the same");
    }

    void testTheAi() {
        Scene scene("human", false);
        const auto smithy = scene.building("human_smithy", { 2000, 2300 }, TeamId::Enemy);
        for (int i = 0; i < 12; ++i) {
            scene.unit("human_shield", { 1900.0f + 50.0f * static_cast<float>(i % 6), i < 6 ? 2050.0f : 2110.0f }, TeamId::Enemy);
        }
        scene.sim.tickUntil([&] { return smithy->trainQueueSize() > 0; }, 600);
        expect(smithy->isResearching(), "an AI with money and an army researches");
        const auto* step = registry().researchStep(smithy->trainQueueAt(0));
        expect(step && (step->line == id("melee_attack") || step->line == id("ground_defense")), "what helps the soldiers it has");

        Scene poor("human", false);
        const auto idle = poor.building("human_smithy", { 2000, 2300 }, TeamId::Enemy);
        poor.sim.tick(300);
        expect(idle->trainQueueSize() == 0, "without an army there is nothing to make stronger");
    }
}

int main() {
    g_dir = std::filesystem::temp_directory_path() / "rts_research";
    std::error_code ec;
    std::filesystem::create_directories(g_dir, ec);
    if (!registry().loadFromDirectory(rts::core::data::DataRoot)) {
        std::cerr << "[rts_research] FAIL: DataRegistry could not load data/\n";
        return 1;
    }

    testWhatThereIs();
    testOneStepAfterTheOther();
    testWhatItIsForHasToBePossible();
    testCalledOff();
    testFallenBuilding();
    testCombatLines();
    testAbilityLines();
    testNothingChangesWhatWasCast();
    testButtons();
    testSavesAndReplays();
    testTheAi();

    std::filesystem::remove_all(g_dir, ec);
    if (g_failures > 0) {
        std::cerr << "[rts_research] " << g_failures << " check(s) failed\n";
        return 1;
    }
    std::cout << "[rts_research] all checks passed\n";
    return 0;
}

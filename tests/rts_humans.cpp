// tests/rts_humans.cpp
//
// The new humans (docs/19 chapter 3.1, ADR-0024): recruits become other soldiers and keep their
// identity, whatever happens on the way; buildings may ask for one of several; tags say what a unit
// is made of; and the skills that need no order: setting up, charging, the wall of shields.

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <memory>
#include <string>
#include <variant>
#include <vector>

#include <nlohmann/json.hpp>

#include "core/command/CommandRouterBase.hpp"
#include "core/command/LogicCommandBus.hpp"
#include "core/data/DataPaths.hpp"
#include "core/manager/CameraManager.hpp"
#include "core/map/MapData.hpp"
#include "core/render/RenderCommand.hpp"
#include "core/render/RenderQueue.hpp"
#include "core/tech/TechTreeValidator.hpp"
#include "core/world/WorldRuntimeServices.hpp"
#include "game/game/GameUIManager.hpp"
#include "game/game/OrderNotice.hpp"
#include "game/game/systems/GameplayQueries.hpp"
#include "sim/SimHarness.hpp"

namespace {
    using nlohmann::json;
    using rts::core::model::ActionType;
    using rts::core::model::Building;
    using rts::core::model::Unit;
    using rts::core::model::Vector2D;
    using rts::core::world::RefusalReason;
    using rts::test::buildingId;
    using rts::test::SimHarness;
    using rts::test::unitId;
    namespace TeamId = rts::core::model::TeamId;
    namespace command = rts::core::command;
    namespace queries = rts::core::manager::queries;

    int g_failures = 0;
    std::filesystem::path g_dir;

    void expect(const bool condition, const std::string& message) {
        if (!condition) {
            std::cerr << "[rts_humans] FAIL: " << message << '\n';
            ++g_failures;
        }
    }

    rts::core::data::DataRegistry& registry() { return rts::core::data::DataRegistry::global(); }
    const rts::core::data::UnitStaticData& kind(const char* id) { return registry().unitOrDefault(unitId(id)); }

    rts::core::app::MatchConfig match() {
        const json map { { "width", 160 }, { "height", 160 }, { "tileSize", 16 },
                         { "startResources", { { "player", { { "gold", 1000 }, { "mana", 1000 } } } } },
                         { "buildings", { { { "start_role", "main_building" }, { "team", "player" }, { "x", 320 }, { "y", 320 } },
                                          { { "start_role", "main_building" }, { "team", "enemy" }, { "x", 2300 }, { "y", 2300 } } } },
                         { "units", json::array() }, { "resources", json::array() }, { "blockedTiles", json::array() } };
        rts::core::app::MatchConfig config;
        config.mapPath = (g_dir / "humans.json").string();
        std::ofstream(config.mapPath) << map.dump();
        config.enemyAiPassive = true;
        config.recordReplay = false;
        config.saveDirectory = g_dir.string();
        return config;
    }

    // The player's hall in a corner, and whatever a test puts there.
    struct Scene {
        Scene() : sim(match()) {}

        std::shared_ptr<Building> building(const char* id, const Vector2D& at, const int team = TeamId::Player) {
            const auto lock = sim.world().acquireWriteLock();
            auto made = std::make_shared<Building>(buildingId(id), at, team);
            sim.world().addElement(made);
            return made;
        }
        std::shared_ptr<Unit> unit(const char* id, const Vector2D& at, const int team = TeamId::Player) {
            const auto lock = sim.world().acquireWriteLock();
            auto made = std::make_shared<Unit>(unitId(id));
            made->setPosition(at);
            made->setTeamId(team);
            sim.world().addElement(made);
            return made;
        }
        // An order for the building, from the player.
        void train(const std::shared_ptr<Building>& at, const char* id) {
            sim.select(at->entityId());
            sim.send(command::TrainUnitCommand(-1, unitId(id)));
        }
        void change(const std::function<void()>& what) {
            const auto lock = sim.world().acquireWriteLock();
            what();
        }
        bool within(const float seconds, const std::function<bool()>& what) {
            return sim.tickUntil(what, SimHarness::secondsToTicks(seconds));
        }
        void wait(const float seconds) { sim.tick(SimHarness::secondsToTicks(seconds)); }
        int gold() { return sim.economy(TeamId::Player).gold; }
        int mana() { return sim.economy(TeamId::Player).mana; }
        int food() { return sim.economy(TeamId::Player).foodUsed; }
        std::size_t count(const char* id) {
            const auto lock = sim.world().acquireReadLock();
            return sim.units(TeamId::Player, unitId(id)).size();
        }
        RefusalReason lastRefusal() {
            const auto lock = sim.world().acquireReadLock();
            const auto& events = rts::core::world::refusalEvents(sim.world());
            return events.empty() ? RefusalReason::None : events.back().refusal.reason;
        }

        SimHarness sim;
    };

    // A building that is complete and can train: only those the match places itself are hooked up,
    // so the map brings them.
    struct Base : Scene {
        explicit Base(const std::vector<std::pair<const char*, Vector2D>>& more = {}) {
            muster = add("human_muster", { 800.0f, 320.0f });
            yard = add("human_drill_yard", { 800.0f, 720.0f });
            for (const auto& [id, at] : more) others.push_back(add(id, at));
            sim.tick();
        }
        std::shared_ptr<Building> add(const char* id, const Vector2D& at) {
            // Built by a citizen on the spot, as in a match, and finished at once.
            const auto citizen = unit("human_citizen", { at.x - 120.0f, at.y });
            sim.select(citizen->entityId());
            sim.send(command::BuildCommand(buildingId(id), at));
            std::shared_ptr<Building> made;
            change([&] {
                const auto found = sim.buildings(TeamId::Player, buildingId(id));
                if (!found.empty()) made = found.back();
                if (made) made->advanceConstruction(1000.0f);
                citizen->takeDamage(100000.0f, nullptr);
                auto resources = sim.world().playerResources(TeamId::Player);
                resources.gold = resources.mana = 1000;
                sim.world().setPlayerResources(TeamId::Player, resources);
            });
            expect(made != nullptr, std::string("the base has a ") + id);
            return made;
        }
        std::shared_ptr<Building> muster, yard;
        std::vector<std::shared_ptr<Building>> others;
    };

    // Ordered where recruits come from: trained there, then on foot to the yard, then a pikeman.
    void testOneOrderMakesAPikeman() {
        Base base;
        base.change([&] { base.yard->setRally({ .point = { 1200.0f, 720.0f } }); });
        const int supply = base.food();
        base.train(base.muster, "human_pike");
        expect(base.gold() == 1000 - 55 && base.mana() == 1000 - 20, "it pays for the recruit and for what comes on top");
        base.sim.tick();
        expect(base.food() == supply + 2, "and takes the food of a pikeman from the start");
        std::shared_ptr<Unit> recruit;
        expect(base.within(8.0f, [&] {
            const auto found = base.sim.units(TeamId::Player, unitId("human_recruit"));
            if (!found.empty()) recruit = found.front();
            return recruit != nullptr;
        }), "a recruit comes out");
        if (!recruit) return;
        const auto id = recruit->entityId();
        expect(recruit->isConverting() && recruit->getAction() == ActionType::Train, "and is on its way at once");
        expect(base.within(20.0f, [&] { return recruit->typeId() == unitId("human_pike"); }), "it becomes a pikeman");
        expect(recruit->entityId() == id && base.count("human_recruit") == 0, "the same unit");
        expect(!recruit->isConverting() && recruit->getHp() == kind("human_pike").maxHp, "a whole one");
        expect(base.food() == supply + 2, "that still takes the food of one");
        expect(base.within(15.0f, [&] { return recruit->getPosition().distanceTo({ 1200.0f, 720.0f }) < 60.0f; }),
               "and goes to the rally point of the yard");
    }

    // At the yard itself: a recruit that is there already, for the extra cost alone.
    void testARecruitKeepsItsWounds() {
        Base base;
        base.train(base.yard, "human_shield");
        expect(base.lastRefusal() == RefusalReason::NothingToConvert && base.gold() == 1000, "no recruit, no shieldbearer");
        expect(rts::core::manager::refusalText({ .reason = RefusalReason::NothingToConvert,
                                                 .missingUnit = unitId("human_recruit") }) == "전직할 신병이 없습니다",
               "and it says so");
        const auto recruit = base.unit("human_recruit", { 1000.0f, 720.0f });
        const auto enemy = base.unit("monster_burrower", { 1080.0f, 900.0f }, TeamId::Enemy);
        base.change([&] { recruit->takeDamage(40.0f, nullptr); });
        base.train(base.yard, "human_shield");
        expect(base.gold() == 1000 - 25 && base.mana() == 1000 - 10 && recruit->isConverting(), "for the extra cost it goes there");

        base.sim.select(recruit->entityId());
        base.sim.send(command::MoveCommand({ 1500.0f, 720.0f }));
        base.sim.send(command::AttackMoveCommand(-1, { 1500.0f, 720.0f }));
        base.sim.send(command::HoldPositionCommand(-1));
        expect(recruit->getAction() == ActionType::Train, "it takes no other orders meanwhile");
        expect(base.within(10.0f, [&] { return recruit->conversion() && recruit->conversion()->training; }), "it is trained");
        base.change([&] { enemy->setPosition({ recruit->getPosition().x + 40.0f, recruit->getPosition().y }); });
        base.wait(2.0f);
        expect(enemy->getHp() == enemy->getMaxHp() && recruit->isConverting(), "and does not fight");
        base.change([&] { enemy->takeDamage(100000.0f, nullptr); });
        const float share = recruit->getHp() / recruit->getMaxHp();
        expect(base.within(8.0f, [&] { return recruit->typeId() == unitId("human_shield"); }), "it becomes a shieldbearer");
        expect(std::abs(recruit->getHp() / recruit->getMaxHp() - share) < 0.001f && share < 0.6f, "with the same share of its HP");
    }

    // docs/20 stage 2: killed on the way or in training. Nothing comes back, and the place is free.
    void testItDiesOnTheWay() {
        for (const bool inTraining : { false, true }) {
            Base base;
            const auto recruit = base.unit("human_recruit", { inTraining ? 960.0f : 1500.0f, 720.0f });
            base.train(base.yard, "human_pike");
            const int gold = base.gold(), mana = base.mana();
            base.wait(inTraining ? 3.0f : 0.5f);
            expect(recruit->conversion() && recruit->conversion()->training == inTraining, "it is where the test wants it");
            const int supply = base.food();
            base.change([&] { recruit->takeDamage(100000.0f, nullptr); });
            base.sim.tick(3);
            expect(!recruit->isConverting() && base.gold() == gold && base.mana() == mana, "the extra cost is lost with it");
            expect(base.food() == supply - 2 && base.count("human_pike") == 0, "and its supply is free");
            expect(base.yard->trainees() == 0, "so is its place");
            const auto next = base.unit("human_recruit", { 960.0f, 720.0f });
            base.train(base.yard, "human_pike");
            expect(base.within(12.0f, [&] { return next->typeId() == unitId("human_pike"); }), "the next one is trained there");
        }
    }

    // docs/20 stage 2: the building falls. The recruits go on as recruits, and the extra cost returns.
    void testTheYardFalls() {
        Base base;
        const auto trained = base.unit("human_recruit", { 960.0f, 720.0f });
        const auto walking = base.unit("human_recruit", { 1700.0f, 720.0f });
        base.train(base.yard, "human_pike");
        base.train(base.yard, "human_shield");
        base.train(base.muster, "human_pike");  // has not even come out yet
        const int gold = base.gold(), mana = base.mana();
        base.wait(2.0f);
        expect(trained->conversion() && trained->conversion()->training && walking->conversion() &&
               !walking->conversion()->training, "one in training, one on its way");
        const float hp = trained->getHp();
        base.change([&] { base.yard->takeDamage(100000.0f, nullptr); });
        base.sim.tick(2);
        expect(!trained->isConverting() && !walking->isConverting() && trained->typeId() == unitId("human_recruit") &&
               trained->getHp() == hp, "both are recruits as before");
        expect(base.gold() == gold + 45 && base.mana() == mana + 30, "and what they cost on top comes back");
        base.sim.select(walking->entityId());
        base.sim.send(command::MoveCommand({ 1700.0f, 1000.0f }));
        expect(base.within(8.0f, [&] { return walking->getPosition().distanceTo({ 1700.0f, 1000.0f }) < 40.0f; }),
               "they take orders again");
        base.wait(3.0f);
        expect(base.count("human_recruit") == 3 && base.gold() == gold + 65 && base.mana() == mana + 50,
               "the one that came out since is a recruit too, and its extra cost comes back");
        base.sim.tick();
        expect(base.food() == 3, "each takes the food of a recruit");
    }

    // Two at a time in the yard. One order after the other, up to five, and off again.
    void testPlacesAndOrders() {
        Base base;
        std::vector<std::shared_ptr<Unit>> recruits;
        for (int i = 0; i < 6; ++i) recruits.push_back(base.unit("human_recruit", { 960.0f, 600.0f + 50.0f * static_cast<float>(i) }));
        for (int i = 0; i < 5; ++i) base.train(base.yard, "human_pike");
        expect(base.gold() == 1000 - 5 * 20, "five in a row");
        base.train(base.yard, "human_pike");
        expect(base.lastRefusal() == RefusalReason::QueueFull && base.gold() == 900, "not a sixth");
        int most = 0;
        base.within(5.0f, [&] {
            const auto busy = std::ranges::count_if(recruits, [](const auto& r) { return r->conversion() && r->conversion()->training; });
            most = std::max(most, static_cast<int>(busy));
            return false;
        });
        expect(most == 2, "two at the same time, not " + std::to_string(most));

        base.sim.select(base.yard->entityId());
        base.sim.send(command::CancelProductionCommand(-1));
        const auto converting = [&] { return std::ranges::count_if(recruits, [](const auto& r) { return r->isConverting(); }); };
        const auto training = std::ranges::count_if(recruits, [](const auto& r) { return r->conversion() && r->conversion()->training; });
        expect(converting() == 4 && training == 2 && base.gold() == 920, "cancelling takes one that waits first, and pays back");
        const auto stopped = std::ranges::find_if(recruits, [](const auto& r) { return r->isConverting(); });
        base.sim.select((*stopped)->entityId());
        base.sim.send(command::StopCommand(-1));
        expect(converting() == 3 && base.gold() == 940 && (*stopped)->getAction() != ActionType::Train, "so does a stop for the unit itself");
        expect(base.within(25.0f, [&] { return converting() == 0; }) && base.count("human_pike") == 3, "the others are done one by one");
        expect(base.gold() == 940, "and nothing is paid twice");
    }

    // The queue of the armory and those who come to it take turns.
    // The panel of the yard lists its recruits, and says that it trains as long as it has any.
    void testThePanelShowsTheTraining() {
        namespace render = rts::core::render;
        Base base;
        command::LogicCommandBus bus;
        command::UICommandRouter router;
        render::RenderQueue queue;
        rts::core::manager::CameraManager camera;
        rts::core::manager::GameUIManager ui(router, bus, queue, base.sim.world(), camera);
        const auto panel = [&] {
            const auto lock = base.sim.world().acquireReadLock();
            ui.syncWithWorld();
            ui.render();
            render::UpdateHudSelection shown;
            for (const auto& item : queue.commands()) {
                if (const auto* update = std::get_if<render::UpdateHudSelection>(&item.data)) shown = *update;
            }
            return shown;
        };
        base.unit("human_recruit", { 800.0f, 1100.0f });
        base.sim.select(base.yard->entityId());
        expect(panel().trainQueue.empty() && panel().action == registry().text("state.idle"), "an empty yard rests");
        base.train(base.yard, "human_pike");
        expect(panel().trainQueue.size() == 1 && panel().action == registry().text("state.train"), "a recruit is on its way to the yard");
        expect(base.within(20.0f, [&] { return base.count("human_pike") == 1; }), "the recruit becomes a pikeman");
        expect(panel().trainQueue.empty() && panel().action == registry().text("state.idle"), "and the yard rests again");
    }

    void testMachinesAndRecruitsShareTheArmory() {
        Base base({ { "human_armory", { 1300.0f, 320.0f } }, { "human_smithy", { 1300.0f, 720.0f } },
                    { "human_spire", { 1500.0f, 720.0f } } });
        base.unit("human_recruit", { 1300.0f, 480.0f });
        base.unit("human_recruit", { 1350.0f, 480.0f });
        base.train(base.others[0], "human_arbalest");
        base.wait(3.0f);
        base.train(base.others[0], "human_trebuchet");
        base.train(base.others[0], "human_arbalest");
        int both = 0;
        base.within(50.0f, [&] {
            both += base.others[0]->trainees() + (base.others[0]->trainProgress() > 0.0f ? 1 : 0) > 1 ? 1 : 0;
            return false;
        });
        expect(both == 0, "one thing at a time");
        expect(base.count("human_arbalest") == 2 && base.count("human_trebuchet") == 1, "and all of it gets done");
    }

    // What a unit asks for is looked at when the order comes, and not again.
    void testRequirements() {
        Base base({ { "human_post", { 1300.0f, 320.0f } } });
        base.train(base.muster, "human_knight");
        expect(base.lastRefusal() == RefusalReason::MissingBuilding && base.gold() == 1000, "no knight without a smithy");
        const auto smithy = base.add("human_smithy", { 1300.0f, 720.0f });
        base.train(base.muster, "human_mage");
        expect(base.lastRefusal() == RefusalReason::MissingBuilding && base.gold() == 1000, "no mage without an academy");
        base.train(base.muster, "human_knight");
        expect(base.gold() == 1000 - 140, "a knight with one");
        base.change([&] { smithy->takeDamage(100000.0f, nullptr); });
        base.sim.tick();
        base.train(base.muster, "human_knight");
        expect(base.gold() == 1000 - 140, "no new one after it fell");
        expect(base.within(45.0f, [&] { return !base.sim.units(TeamId::Player, unitId("human_knight")).empty(); }),
               "the one ordered before is finished");
    }

    void writeData(const char* file, const char* text) {
        const auto dir = g_dir / "data";
        std::filesystem::create_directories(dir);
        std::ofstream(dir / file) << text;
    }

    // "A or B", and tags that nobody knows. Changes the data, so it comes last.
    void testDataIsRead() {
        writeData("buildings.json", R"({ "buildings": [
            { "id": "shrine", "goldCost": 10, "requirements": ["human_muster", ["human_smithy", "human_spire"]] } ] })");
        writeData("units.json", R"({ "units": [
            { "id": "golem", "tags": ["machine", "summoned"] }, { "id": "riddle", "tags": ["cheese"] },
            { "id": "backwards", "attackRange": 100, "minRange": 120 },
            { "id": "twice", "convertsFrom": "human_pike" } ] })");
        registry().loadFromDirectory((g_dir / "data").string());
        rts::core::tech::TechState state;
        const auto allowed = [&] { return rts::core::tech::TechTreeValidator::canBuild(state, buildingId("shrine")); };
        state.completedBuildings = { buildingId("human_smithy") };
        expect(!allowed().ok && allowed().missingBuilding == buildingId("human_muster"), "both parts are asked for");
        state.completedBuildings = { buildingId("human_muster") };
        expect(!allowed().ok && allowed().missingBuilding == buildingId("human_smithy"), "it names the first of two");
        state.completedBuildings.insert(buildingId("human_spire"));
        expect(allowed().ok, "either of them will do");

        using rts::core::data::UnitTag;
        const auto& golem = kind("golem");
        expect(golem.has(UnitTag::Machine) && golem.has(UnitTag::Summoned) && !golem.has(UnitTag::Living), "tags are read");
        expect(kind("human_pike").has(UnitTag::Living) && !kind("human_glider").has(UnitTag::Living), "the living need none");
        expect(!registry().unit(unitId("riddle")) && !registry().unit(unitId("backwards")), "what makes no sense is refused");
        expect(!kind("twice").convertsFrom.valid(), "nobody is made of someone who is made of another");
    }

    // A glider wears light armor and is a machine all the same.
    void testHealersKnowMachines() {
        Scene scene;
        const auto priest = scene.unit("priest", { 1000.0f, 1000.0f });
        const auto glider = scene.unit("human_glider", { 1060.0f, 1000.0f });
        const auto knight = scene.unit("human_knight", { 1060.0f, 1060.0f });
        scene.change([&] { glider->takeDamage(50.0f, nullptr); knight->takeDamage(50.0f, nullptr); });
        const float broken = glider->getHp(), wounded = knight->getHp();
        scene.wait(6.0f);
        expect(knight->getHp() > wounded && glider->getHp() == broken, "a priest heals the knight, not the glider");
    }

    // Seconds until it starts to shoot at a target in reach, after it has walked up to it.
    float firstShot(const char* id, const float distance) {
        Scene scene;
        const auto shooter = scene.unit(id, { 700.0f, 1000.0f });
        const auto target = scene.building("monster_larder", { 1300.0f, 1000.0f }, TeamId::Enemy);
        scene.sim.select(shooter->entityId());
        scene.sim.send(command::MoveCommand({ 1300.0f - distance, 1000.0f }));
        if (!scene.within(20.0f, [&] { return shooter->getAction() != ActionType::Move; })) return -1.0f;
        scene.change([&] { shooter->attack(target.get()); });
        int ticks = 0;
        const bool shot = scene.within(10.0f, [&] { ++ticks; return shooter->swing() && shooter->swing()->elapsed > 0.0f; });
        return shot ? static_cast<float>(ticks) / 30.0f : -1.0f;
    }

    void testMachinesSetThemselvesUp() {
        const float trebuchet = firstShot("human_trebuchet", 330.0f), arbalest = firstShot("human_arbalest", 220.0f);
        const float javelin = firstShot("human_javelineer", 160.0f);
        expect(trebuchet >= 1.7f && trebuchet <= 2.3f, "a trebuchet needs two seconds (" + std::to_string(trebuchet) + ")");
        expect(arbalest >= 0.5f && arbalest <= 1.1f, "an arbalest a little less than one (" + std::to_string(arbalest) + ")");
        expect(javelin >= 0.0f && javelin <= 0.3f, "a javelin none (" + std::to_string(javelin) + ")");

        Scene scene;
        const auto machine = scene.unit("human_trebuchet", { 1000.0f, 1000.0f });
        const auto near = scene.unit("monster_burrower", { 1080.0f, 1000.0f }, TeamId::Enemy);
        scene.change([&] { near->holdPosition(); });
        scene.wait(6.0f);
        expect(near->getHp() == near->getMaxHp() && !machine->canAttackTarget(near.get()), "it cannot hit what is right beside it");
        scene.change([&] { near->setPosition({ 1260.0f, 1000.0f }); });
        expect(machine->canAttackTarget(near.get()) &&
               scene.within(10.0f, [&] { return near->getHp() < near->getMaxHp(); }), "it hits what is farther away");
    }

    // The damage a knight does with its first two blows after so many pixels.
    std::vector<float> knightBlows(const float run, const char* victimId) {
        Scene scene;
        const auto victim = scene.unit(victimId, { 1400.0f, 1000.0f }, TeamId::Enemy);
        const auto knight = scene.unit("human_knight", { 1400.0f - run, 1000.0f });
        scene.wait(1.5f);
        scene.change([&] { victim->holdPosition(); knight->attack(victim.get()); });
        std::vector<float> blows;
        float hp = victim->getHp();
        scene.within(12.0f, [&] {
            if (victim->getHp() < hp) blows.push_back(hp - victim->getHp());
            hp = victim->getHp();
            return blows.size() == 2;
        });
        blows.resize(2, 0.0f);
        return blows;
    }

    // docs/20 stage 2: a charge is stopped by a pike.
    void testCharges() {
        const auto far = knightBlows(400.0f, "monster_ogre"), near = knightBlows(110.0f, "monster_ogre");
        const auto pikes = knightBlows(400.0f, "human_pike");
        expect(std::abs(far[0] - near[0] - 14.0f) < 0.01f, "a run of 300 px makes the blow 14 harder (" +
               std::to_string(far[0]) + " and " + std::to_string(near[0]) + ")");
        expect(std::abs(far[1] - near[1]) < 0.01f, "only the first one");
        expect(std::abs(pikes[0] - pikes[1]) < 0.01f && pikes[0] > 0.0f, "a pike that is held out in time takes the run out of it (" +
               std::to_string(pikes[0]) + ", then " + std::to_string(pikes[1]) + ")");

        // Along a corner: far enough on the whole, but not straight.
        Scene scene;
        const auto knight = scene.unit("human_knight", { 1000.0f, 1000.0f });
        scene.sim.select(knight->entityId());
        scene.sim.send(command::MoveCommand({ 1120.0f, 1000.0f }));
        scene.sim.tick(3);  // on its way: the next order waits for the end of this one
        scene.sim.send(command::MoveCommand({ 1120.0f, 1120.0f }, true));
        bool charged = false;
        scene.within(4.0f, [&] { charged = charged || knight->isCharging(); return knight->getAction() == ActionType::Idle; });
        expect(!charged, "a way round a corner is no run-up");
        scene.sim.send(command::MoveCommand({ 1120.0f, 1500.0f }));
        expect(scene.within(3.0f, [&] { return knight->isCharging(); }), "a straight one is");
        expect(scene.within(5.0f, [&] { return knight->getAction() == ActionType::Idle; }), "it arrives");
        scene.sim.tick(2);
        expect(!knight->isCharging(), "and loses it when it stands");
    }

    void testTheWallOfShields() {
        using rts::core::data::WeaponType;
        Scene scene;
        const auto left = scene.unit("human_shield", { 1000.0f, 1000.0f });
        const auto right = scene.unit("human_shield", { 1000.0f, 1080.0f });
        const auto alone = scene.unit("human_shield", { 1000.0f, 1400.0f });
        scene.sim.select(left->entityId());
        for (const auto& soldier : { left, right, alone }) {
            scene.sim.select(soldier->entityId());
            const auto at = soldier->getPosition();
            scene.sim.send(command::MoveCommand({ at.x + 200.0f, at.y }));  // so they look to the right
        }
        scene.within(6.0f, [&] { return left->getAction() == ActionType::Idle && right->getAction() == ActionType::Idle &&
                                        alone->getAction() == ActionType::Idle; });
        const auto at = left->getPosition();
        const auto takes = [&](const Unit& unit, const float dx, const float dy, const WeaponType weapon = WeaponType::Pierce) {
            return unit.shieldedDamage(100.0f, weapon, { unit.getPosition().x + dx, unit.getPosition().y + dy });
        };
        expect(takes(*left, 300.0f, 0.0f) == 100.0f, "not at once");
        scene.wait(1.2f);
        expect(takes(*left, 300.0f, 0.0f) == 75.0f && takes(*right, 300.0f, 0.0f) == 75.0f, "two that stand keep a quarter off");
        expect(takes(*left, 200.0f, 300.0f) == 75.0f && takes(*left, 200.0f, 380.0f) == 100.0f, "up to 60 degrees to the side");
        expect(takes(*left, -300.0f, 0.0f) == 100.0f, "not from behind");
        expect(takes(*left, 300.0f, 0.0f, WeaponType::Magic) == 100.0f, "only arrows and spears");
        expect(takes(*alone, 300.0f, 0.0f) == 100.0f, "one alone is no wall");
        scene.sim.select(left->entityId());
        scene.sim.send(command::MoveCommand({ at.x + 60.0f, at.y }));
        scene.sim.tick(5);
        expect(takes(*left, 300.0f, 0.0f) == 100.0f && takes(*right, 300.0f, 0.0f) == 100.0f, "walking opens it");
    }

    void testHitsArePassedOn() {
        const auto lost = [](const std::shared_ptr<Unit>& unit) { return unit->getMaxHp() - unit->getHp(); };
        using rts::core::data::damageMultiplier;
        using rts::core::data::WeaponType;
        const float onWorker = damageMultiplier(WeaponType::Magic, kind("monster_burrower").armorType);
        Scene scene;
        const auto mage = scene.unit("human_mage", { 1000.0f, 1000.0f });
        const auto struck = scene.unit("monster_burrower", { 1190.0f, 1000.0f }, TeamId::Enemy);
        const auto close = scene.unit("monster_burrower", { 1190.0f, 1055.0f }, TeamId::Enemy);
        const auto second = scene.unit("monster_burrower", { 1240.0f, 1030.0f }, TeamId::Enemy);
        const auto third = scene.unit("monster_burrower", { 1255.0f, 1015.0f }, TeamId::Enemy);
        const auto above = scene.unit("monster_harpy", { 1200.0f, 1010.0f }, TeamId::Enemy);
        for (const auto& unit : { struck, close, second, third, above }) scene.change([&] { unit->holdPosition(); });
        scene.change([&] { mage->attack(struck.get()); });
        expect(scene.within(5.0f, [&] { return lost(struck) > 0.0f; }), "the mage hits");
        expect(std::abs(lost(struck) - kind("human_mage").attackDamage * onWorker) < 0.01f, "in full (" + std::to_string(lost(struck)) + ")");
        const float passedOn = kind("human_mage").attackDamage * 0.35f * onWorker;
        expect(std::abs(lost(close) - passedOn) < 0.01f && std::abs(lost(second) - passedOn) < 0.01f,
               "and passes a third on to two others (" + std::to_string(lost(close)) + ")");
        expect(lost(third) == 0.0f && lost(above) == 0.0f, "not to a third, nor to one in the air");

        Scene raid;
        const auto glider = raid.unit("human_glider", { 1000.0f, 1000.0f });
        const auto worker = raid.unit("monster_burrower", { 1130.0f, 1000.0f }, TeamId::Enemy);
        const auto beside = raid.unit("monster_burrower", { 1130.0f, 1060.0f }, TeamId::Enemy);
        const auto house = raid.building("monster_larder", { 1130.0f, 920.0f }, TeamId::Enemy);
        raid.change([&] { worker->holdPosition(); beside->holdPosition(); glider->attack(worker.get()); });
        expect(raid.within(5.0f, [&] { return lost(worker) > 0.0f; }), "the glider hits");
        const float wall = house->getMaxHp() - house->getHp();
        const float onWall = kind("human_glider").attackDamage * 0.4f * 0.5f * damageMultiplier(WeaponType::Magic, house->armorType());
        expect(std::abs(lost(beside) - kind("human_glider").attackDamage * 0.4f * onWorker) < 0.01f && std::abs(wall - onWall) < 0.01f,
               "a building beside it takes half of what a soldier does (" + std::to_string(wall) + ")");
    }

    void testRidersOfTheSky() {
        Scene scene;
        const auto rider = scene.unit("human_skyguard", { 1000.0f, 1000.0f });
        const auto walker = scene.unit("monster_burrower", { 1080.0f, 1000.0f }, TeamId::Enemy);
        const auto flyer = scene.unit("monster_harpy", { 1000.0f, 1170.0f }, TeamId::Enemy);
        scene.change([&] { flyer->holdPosition(); walker->holdPosition(); });
        expect(scene.within(3.0f, [&] { return rider->attackTarget() != nullptr; }) && rider->attackTarget() == flyer.get(),
               "it goes for the flyer, though the worker is nearer");
        expect(scene.within(5.0f, [&] { return flyer->getHp() < flyer->getMaxHp(); }) &&
               std::abs(flyer->getMaxHp() - flyer->getHp() - (kind("human_skyguard").attackDamage + 5.0f) * rts::core::data::damageMultiplier(
                   rts::core::data::WeaponType::Pierce, flyer->armorType())) < 0.01f, "and hits it with five more");
    }

    void testCouriersPointThemOut() {
        Scene scene;
        const auto courier = scene.unit("human_courier", { 1000.0f, 1000.0f });
        const auto enemy = scene.unit("monster_ogre", { 1060.0f, 1000.0f }, TeamId::Enemy);
        scene.change([&] { enemy->holdPosition(); courier->attack(enemy.get()); });
        expect(scene.within(4.0f, [&] { return enemy->getHp() < enemy->getMaxHp(); }), "the courier hits it");
        scene.change([&] {
            courier->takeDamage(100000.0f, nullptr);
            enemy->setPosition({ 1800.0f, 1400.0f });
        });
        const auto seen = [&] {
            const auto lock = scene.sim.world().acquireReadLock();
            const auto cell = scene.sim.world().gridTransform().worldToGrid(enemy->getPosition());
            return scene.sim.world().fog(TeamId::Player).get(cell.x, cell.y) ==
                   rts::core::map::FogOfWar::State::Visible;
        };
        scene.wait(1.0f);
        expect(seen(), "it stays in sight");
        scene.wait(4.0f);
        expect(!seen(), "for four seconds");
    }

    // Maps with roles, and those from before them.
    void testMapsNameRoles() {
        const auto path = (g_dir / "roles.json").string();
        const auto load = [&](const json& hall, const json& worker) {
            const json map { { "buildings", { hall } }, { "units", { worker } } };
            std::ofstream(path) << map.dump();
            return rts::core::map::loadMap(path);
        };
        const json at { { "team", "player" }, { "x", 300 }, { "y", 300 } };
        const auto with = [&](const char* key, const char* value) { auto e = at; e[key] = value; return e; };
        const auto now = load(with("start_role", "main_building"), with("start_role", "worker"));
        const auto before = load(with("type", "town_hall"), with("type", "worker"));
        const auto fixed = load(with("type", "human_capital"), with("type", "human_recruit"));
        expect(now.buildings.size() == 1 && now.buildings[0].role && now.units.size() == 1 && now.units[0].role, "roles are read");
        expect(before.buildings.size() == 1 && before.buildings[0].role && before.units[0].role, "the old names mean the same");
        expect(fixed.buildings.size() == 1 && !fixed.buildings[0].role && !fixed.units[0].role, "a named one is that one");
    }

    // Everything at once, saved and loaded again in the middle of it, and played back.
    void testSavesAndReplays() {
        const auto play = [](const int savedAt) {
            Base base({ { "human_armory", { 1300.0f, 320.0f } } });
            for (int i = 0; i < 3; ++i) base.unit("human_recruit", { 1000.0f + 60.0f * static_cast<float>(i), 900.0f });
            base.unit("human_knight", { 1200.0f, 1200.0f });
            base.unit("human_courier", { 1200.0f, 1300.0f });
            base.unit("human_mage", { 1200.0f, 1400.0f });
            base.unit("human_trebuchet", { 1100.0f, 1300.0f });
            base.unit("human_shield", { 1200.0f, 1000.0f });
            base.unit("human_shield", { 1200.0f, 1070.0f });
            for (int i = 0; i < 6; ++i) {
                base.unit(i % 2 ? "monster_venom" : "monster_herder", { 1700.0f, 1100.0f + 60.0f * static_cast<float>(i) }, TeamId::Enemy);
            }
            base.sim.send(command::SelectArmyCommand());
            base.train(base.yard, "human_pike");
            base.train(base.yard, "human_shield");
            base.train(base.others[0], "human_arbalest");
            base.train(base.muster, "human_pike");
            base.sim.send(command::SelectArmyCommand());
            base.sim.send(command::AttackMoveCommand(-1, { 1700.0f, 1250.0f }));
            for (int tick = 0; tick < 900; ++tick) {
                if (tick == savedAt) {
                    const auto before = base.sim.worldHash();
                    base.sim.send(command::SaveGameCommand());
                    base.sim.send(command::LoadGameCommand());
                    expect(base.sim.worldHash() == before, "loaded at tick " + std::to_string(savedAt) + ", the match is the saved one");
                }
                base.sim.tick();
            }
            return base.sim.worldHash();
        };
        const auto straight = play(-1);
        for (const int at : { 10, 60, 150, 200, 260, 330, 450, 600 }) {
            expect(play(at) == straight, "saved at tick " + std::to_string(at) + ", the match goes on the same");
        }
    }
}

int main() {
    g_dir = std::filesystem::temp_directory_path() / "rts_humans";
    std::error_code ec;
    std::filesystem::create_directories(g_dir, ec);
    if (!registry().loadFromDirectory(rts::core::data::DataRoot)) {
        std::cerr << "[rts_humans] FAIL: DataRegistry could not load data/\n";
        return 1;
    }

    testOneOrderMakesAPikeman();
    testARecruitKeepsItsWounds();
    testItDiesOnTheWay();
    testTheYardFalls();
    testPlacesAndOrders();
    testThePanelShowsTheTraining();
    testMachinesAndRecruitsShareTheArmory();
    testRequirements();
    testHealersKnowMachines();
    testMachinesSetThemselvesUp();
    testCharges();
    testTheWallOfShields();
    testHitsArePassedOn();
    testRidersOfTheSky();
    testCouriersPointThemOut();
    testMapsNameRoles();
    testSavesAndReplays();
    testDataIsRead();

    std::filesystem::remove_all(g_dir, ec);
    if (g_failures > 0) {
        std::cerr << "[rts_humans] " << g_failures << " check(s) failed\n";
        return 1;
    }
    std::cout << "[rts_humans] all checks passed\n";
    return 0;
}

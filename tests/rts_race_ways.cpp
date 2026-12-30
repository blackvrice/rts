// tests/rts_race_ways.cpp
//
// What the six races do in different ways (docs/19 chapter 7, ADR-0033): how buildings get HP back, how
// soldiers do, and how workers bring in resources. With --income it prints what each race earns under the
// same conditions, for tuning the numbers in data/.

#include <algorithm>
#include <array>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

#include "core/data/DataPaths.hpp"
#include "core/model/ResourceNode.hpp"
#include "game/game/CommandTooltip.hpp"
#include "game/game/systems/BuildingMendSystem.hpp"
#include "game/game/systems/ConstructionSystem.hpp"
#include "game/game/systems/EconomySystem.hpp"
#include "game/game/systems/RemainsSystem.hpp"
#include "sim/SimHarness.hpp"

namespace {
    using nlohmann::json;
    using rts::core::manager::BuildingMendSystem;
    using rts::core::model::ActionType;
    using rts::core::model::Building;
    using rts::core::model::ResourceNode;
    using rts::core::model::Unit;
    using rts::core::model::Vector2D;
    using rts::core::type::TypeId;
    using rts::core::world::RefusalReason;
    using rts::test::buildingId;
    using rts::test::SimHarness;
    using rts::test::unitId;
    namespace TeamId = rts::core::model::TeamId;
    namespace command = rts::core::command;

    int g_failures = 0;
    std::filesystem::path g_dir;

    void expect(const bool condition, const std::string& message) {
        if (!condition) {
            std::cerr << "[rts_race_ways] FAIL: " << message << '\n';
            ++g_failures;
        }
    }

    rts::core::data::DataRegistry& registry() { return rts::core::data::DataRegistry::global(); }

    struct Race {
        const char* id;
        const char* worker;
        const char* mine;     // on mana
        const char* house;    // some other building
        const char* soldier;
    };
    constexpr std::array kRaces {
        Race { "human", "human_citizen", "human_refinery", "human_quarters", "human_recruit" },
        Race { "monster", "monster_burrower", "monster_crystal_pit", "monster_larder", "monster_herder" },
        Race { "fae", "fae_keeper", "fae_mana_spring", "fae_moon_post", "fae_longbow" },
        Race { "dwarf", "dwarf_miner", "dwarf_steam_drill", "dwarf_miner_lodge", "dwarf_bulwark" },
        Race { "undead", "undead_digger", "undead_soul_well", "undead_sealed_tomb", "undead_bones" },
        Race { "demon", "demon_scribe", "demon_abyss_mine", "demon_oath_stele", "demon_chain" }
    };

    // Two halls far from each other. The other side is poor: its workers would come and take places at the same
    // resources, for even a passive computer gathers. Gold and mana lie `distance` to the right of the player's.
    struct Scene {
        explicit Scene(const char* race, const int gold = 1000, const int mana = 1000, const float distance = 260.0f,
                       const std::vector<int>& mines = {})
            : sim(config(race, gold, mana, distance, mines)) {
            const auto lock = sim.world().acquireReadLock();
            for (const auto& one : sim.all<Building>()) {
                if (one->getTeamId() == TeamId::Player) hall = one;
            }
        }

        static rts::core::app::MatchConfig config(const char* race, const int gold, const int mana, const float distance,
                                                  const std::vector<int>& mines) {
            json resources = json::array();
            for (std::size_t i = 0; i < mines.size(); ++i) {
                resources.push_back({ { "type", mines[i] == 1 ? "mana" : "gold" }, { "x", 640 + distance },
                                      { "y", 640 + 110 * static_cast<int>(i) - 55 * static_cast<int>(mines.size() - 1) } });
            }
            const json map { { "width", 160 }, { "height", 160 }, { "tileSize", 16 },
                             { "startResources", { { "player", { { "gold", gold }, { "mana", mana } } },
                                                   { "enemy", { { "gold", 0 }, { "mana", 0 } } } } },
                             { "buildings", { { { "start_role", "main_building" }, { "team", "player" }, { "x", 640 }, { "y", 640 } },
                                              { { "start_role", "main_building" }, { "team", "enemy" }, { "x", 2300 }, { "y", 2300 } } } },
                             { "units", json::array() }, { "resources", resources } };
            rts::core::app::MatchConfig result;
            result.mapPath = (g_dir / "ways.json").string();
            std::ofstream(result.mapPath) << map.dump();
            result.enemyAiPassive = true;
            result.recordReplay = false;
            result.saveDirectory = g_dir.string();
            result.races[TeamId::Player] = TypeId::intern(race);
            return result;
        }

        std::shared_ptr<Unit> unit(const char* id, const Vector2D& at, const int team = TeamId::Player) {
            const auto lock = sim.world().acquireWriteLock();
            auto made = std::make_shared<Unit>(unitId(id));
            made->setPosition(at);
            made->setTeamId(team);
            sim.world().addElement(made);
            return made;
        }
        std::shared_ptr<Building> building(const char* id, const Vector2D& at, const int team = TeamId::Player,
                                           const bool finished = true) {
            const auto lock = sim.world().acquireWriteLock();
            auto made = std::make_shared<Building>(buildingId(id), at, team);
            sim.world().addElement(made);
            return made;
        }
        void change(const std::function<void()>& what) {
            const auto lock = sim.world().acquireWriteLock();
            what();
        }
        void hurt(Building& one, const float part) {
            change([&] { one.setHp(one.getMaxHp() * part); });
        }
        void wait(const float seconds) { sim.tick(SimHarness::secondsToTicks(seconds)); }
        void have(const int gold, const int mana, const int remains) {
            change([&] {
                auto resources = sim.world().playerResources(TeamId::Player);
                resources.gold = gold;
                resources.mana = mana;
                resources.remains = remains;
                sim.world().setPlayerResources(TeamId::Player, resources);
            });
        }
        rts::core::model::PlayerResourceState bank() { return sim.economy(TeamId::Player); }
        std::vector<std::shared_ptr<ResourceNode>> nodes() {
            const auto lock = sim.world().acquireReadLock();
            return sim.all<ResourceNode>();
        }
        void gather(const std::vector<std::shared_ptr<Unit>>& workers, ResourceNode& node) {
            change([&] { for (const auto& worker : workers) rts::core::manager::EconomySystem {}.gatherAt(sim.world(), *worker, node); });
        }

        SimHarness sim;
        std::shared_ptr<Building> hall;
    };

    // ── What each race earns ──

    struct Income {
        std::array<int, 3> gold {}, mana {};  // after 1, 3 and 5 minutes
        int goldLeft = 0, wasted = 0;
    };

    Income income(const Race& race, const float distance, const int onGold, const int onMana) {
        Scene scene(race.id, 0, 0, distance, { 0, 1, 0 });
        const auto nodes = scene.nodes();
        std::vector<std::shared_ptr<Unit>> gold, mana;
        ResourceNode* vein = nullptr;
        std::vector<ResourceNode*> mines;
        for (const auto& node : nodes) {
            if (node->type() == ResourceNode::ResourceType::Mana) vein = node.get();
            else mines.push_back(node.get());
        }
        const auto well = scene.building(race.mine, vein->getPosition());
        scene.sim.tick();
        for (int i = 0; i < onGold; ++i) {
            gold.push_back(scene.unit(race.worker, { 640.0f + 140.0f, 560.0f + 40.0f * static_cast<float>(i) }));
            scene.gather({ gold.back() }, *mines[static_cast<std::size_t>(i) % mines.size()]);
        }
        for (int i = 0; i < onMana; ++i) {
            mana.push_back(scene.unit(race.worker, { 640.0f + 140.0f, 560.0f + 40.0f * static_cast<float>(onGold + i) }));
            scene.gather({ mana.back() }, *vein);
        }
        Income result;
        constexpr std::array kMinutes { 1, 3, 5 };
        int minute = 0;
        for (std::size_t i = 0; i < kMinutes.size(); ++i) {
            scene.wait(60.0f * static_cast<float>(kMinutes[i] - minute));
            minute = kMinutes[i];
            result.gold[i] = scene.bank().gold;
            result.mana[i] = scene.bank().mana;
        }
        for (const auto* mine : mines) result.goldLeft += mine->remaining();
        const auto lock = scene.sim.world().acquireReadLock();
        const auto& record = scene.sim.world().record().players.at(TeamId::Player);
        result.wasted = record.goldWasted + record.manaWasted;
        return result;
    }

    void printIncome(const std::vector<float>& distances) {
        for (const float distance : distances) {
            for (const auto& race : kRaces) {
                const auto got = income(race, distance, 4, 3);
                std::printf("%4.0f %-8s gold %4d %4d %4d  mana %4d %4d %4d  left %5d wasted %d\n", distance, race.id,
                            got.gold[0], got.gold[1], got.gold[2], got.mana[0], got.mana[1], got.mana[2], got.goldLeft, got.wasted);
                std::fflush(stdout);
            }
        }
    }

    // ── Buildings ──

    // Whether a worker of that kind gets HP into the building when it is told to, and what that costs.
    float workedFor(Scene& scene, const std::shared_ptr<Unit>& worker, Building& building, const float seconds) {
        const float before = building.getHp();
        scene.sim.select(worker->entityId());
        scene.sim.send(command::RepairCommand(building.getPosition()));
        scene.sim.send(command::AttackCommand(building.getPosition(), false, building.entityId()));
        scene.wait(seconds);
        return building.getHp() - before;
    }

    // Everybody tries everything on a hurt building of each race. Only what the race may do gives it HP.
    void testOneWayForEachRace() {
        for (const auto& race : kRaces) {
            const std::string name = race.id;
            const auto& rule = registry().race(TypeId::intern(race.id))->buildingRepair;
            Scene scene(race.id);
            scene.have(1000, 1000, 0);
            const auto house = scene.building(race.house, { 1100.0f, 640.0f });
            expect(registry().buildingOrDefault(house->typeId()).repair.kind == rule.kind, name + ": its buildings all go by its rule");
            const float most = house->getMaxHp();
            // What it gets without anybody, in as long as an order below has.
            const float alone = rule.kind == rts::core::data::BuildingRepairKind::Regrow ? most * rule.percentPerSecond.toFloat() / 100.0f : 0.0f;
            constexpr float kSeconds = 4.0f;
            for (const auto& other : kRaces) {
                scene.hurt(*house, 0.4f);
                scene.change([&] { house->takeDamage(1.0f, nullptr); });  // so that nothing is calm
                const auto worker = scene.unit(other.worker, { 1100.0f, 760.0f });
                const int gold = scene.bank().gold;
                const float got = workedFor(scene, worker, *house, kSeconds);
                const int paid = gold - scene.bank().gold;
                if (rule.isByWorkers() && &other == &race) {
                    expect(got > rule.hpPerSecond * 1.5f && got <= rule.hpPerSecond * kSeconds, name + ": its worker repairs (" + std::to_string(got) + ")");
                    expect(paid == static_cast<int>(std::ceil(got / static_cast<float>(rule.hpPerGold))), name + ": for its price (" + std::to_string(paid) + ")");
                } else {
                    expect(got <= alone * (kSeconds + 1.0f) + 0.01f && paid == 0,
                           name + ": a " + other.worker + " does nothing for it (" + std::to_string(got) + ")");
                }
                scene.change([&] { worker->takeDamage(1000.0f, nullptr); });
                scene.sim.tick();
            }
            // Healers of units, auras and fields are none of its business.
            scene.hurt(*house, 0.4f);
            scene.change([&] { house->takeDamage(1.0f, nullptr); });
            const float before = house->getHp();
            const auto pollen = scene.unit("fae_pollen", { 1100.0f, 780.0f });
            scene.unit("human_medic", { 1000.0f, 760.0f });
            scene.unit("dwarf_fitter", { 1200.0f, 760.0f });
            scene.change([&] { pollen->setMp(200); pollen->beginCast({ 1100.0f, 640.0f }, {}, false); });
            scene.wait(5.0f);
            expect(house->getHp() - before <= alone * 6.0f + 0.01f, name + ": no healer and no field gives it HP");
            // The button does something only for those that have one.
            const float half = house->getHp();
            scene.have(1000, 1000, 5);
            scene.sim.select(house->entityId());
            scene.sim.send(command::MendBuildingCommand());
            const auto bank = scene.bank();
            const float gain = house->getHp() - half;
            expect(rule.isByButton() ? std::abs(gain - most * rule.percent.toFloat() / 100.0f) < 0.01f : gain == 0.0f,
                   name + ": the button gives " + std::to_string(gain));
            const bool remains = rule.kind == rts::core::data::BuildingRepairKind::Remains;
            expect(bank.gold == 1000 && bank.remains == 5 - (remains ? rule.cost : 0) &&
                   bank.mana == 1000 - (rule.isByButton() && !remains ? rule.cost : 0), name + ": and costs what it should");
        }
    }

    void testWorkersShareARepair() {
        for (const auto& race : { kRaces[0], kRaces[3] }) {
            const std::string name = race.id;
            const auto& rule = registry().race(TypeId::intern(race.id))->buildingRepair;
            Scene scene(race.id);
            const auto house = scene.building(race.house, { 1100.0f, 640.0f });
            scene.hurt(*house, 0.1f);
            std::vector<std::shared_ptr<Unit>> crew;
            for (int i = 0; i < 4; ++i) crew.push_back(scene.unit(race.worker, { 1000.0f + 60.0f * static_cast<float>(i), 740.0f }));
            scene.sim.send(command::SelectCommand({ 960.0f, 700.0f }, { 1240.0f, 780.0f }));
            scene.sim.send(command::AttackCommand(house->getPosition(), false, house->entityId()));
            scene.wait(2.0f);
            const float before = house->getHp();
            scene.wait(4.0f);
            const float got = house->getHp() - before;
            expect(std::abs(got - 8.0f * static_cast<float>(rule.hpPerSecond)) <= 2.0f, name + ": four are no faster than two (" + std::to_string(got) + ")");
            const auto working = std::ranges::count_if(crew, [](const auto& one) { return one->getAction() == ActionType::Build; });
            expect(working == 2, name + ": the others are free (" + std::to_string(working) + " work)");
            const auto extra = *std::ranges::find_if(crew, [](const auto& one) { return one->getAction() != ActionType::Build; });
            {
                const auto lock = scene.sim.world().acquireReadLock();
                expect(BuildingMendSystem::repairRefusal(scene.sim.world(), *extra, *house).reason == RefusalReason::EnoughRepairers,
                       name + ": and the player hears why a third one is not taken");
            }

            // Every coin buys its HP, whoever stops and goes on.
            const float start = house->getHp();
            const int paidBefore = scene.bank().gold;
            for (int i = 0; i < 9; ++i) {
                scene.sim.select(crew.front()->entityId());
                scene.sim.send(command::RepairCommand(house->getPosition()));
                scene.sim.tick(13);
                scene.sim.send(command::StopCommand(-1));
                scene.sim.tick(2);
            }
            const float bought = house->getHp() - start;
            expect(bought > 0.0f && std::abs(static_cast<float>(paidBefore - scene.bank().gold) - bought / static_cast<float>(rule.hpPerGold)) < 1.01f,
                   name + ": stopping and going on does not change the price");

            // The enemy's, a whole one and one that has just fallen.
            const auto enemy = scene.building(race.house, { 1500.0f, 640.0f }, TeamId::Enemy);
            scene.hurt(*enemy, 0.5f);
            const int gold = scene.bank().gold;
            scene.sim.select(crew.front()->entityId());
            scene.sim.send(command::RepairCommand(enemy->getPosition()));
            scene.wait(5.0f);
            expect(enemy->getHp() == enemy->getMaxHp() * 0.5f, name + ": nobody repairs for the enemy");
            scene.sim.send(command::RepairCommand(house->getPosition()));
            scene.sim.tickUntil([&] { return house->getHp() == house->getMaxHp(); }, 9000);
            expect(house->getHp() == house->getMaxHp(), name + ": it gets whole");
            const int whole = scene.bank().gold;
            scene.sim.send(command::RepairCommand(house->getPosition()));
            scene.wait(1.0f);
            expect(scene.bank().gold == whole && whole < gold, name + ": and then nothing more is paid");
            scene.hurt(*house, 0.5f);
            scene.sim.send(command::RepairCommand(house->getPosition()));
            scene.change([&] { house->takeDamage(100000.0f, nullptr); });
            scene.wait(1.0f);
            expect(house->getAction() == ActionType::Dead && scene.bank().gold == whole, name + ": a fallen one stays down");

            // A site is built, not repaired: it costs nothing more, and the rule has no part in it.
            const auto site = scene.building(race.house, { 1100.0f, 1100.0f });
            scene.change([&] { site->beginConstruction(20.0f, 10.0f); });
            scene.sim.select(crew.front()->entityId());
            scene.sim.send(command::RepairCommand(site->getPosition()));
            expect(scene.sim.tickUntil([&] { return site->isComplete(); }, 1800) && scene.bank().gold == whole,
                   name + ": a site is finished without paying for repairs");
        }
    }

    // The same damage again and again: a tree grows on, and a den waits until it is over.
    void testBuildingsThatHealByThemselves() {
        const auto lived = [](const char* race, const char* id, const float every, const int blows, const float after) {
            Scene scene(race);
            const auto one = scene.building(id, { 1100.0f, 640.0f });
            scene.hurt(*one, 0.5f);
            const float before = one->getHp();
            float taken = 0.0f;
            for (int i = 0; i < blows; ++i) {
                const float hp = one->getHp();
                scene.change([&] { one->takeDamage(5.0f, nullptr); });
                taken += hp - one->getHp();
                scene.wait(every);
            }
            scene.wait(after);
            return (one->getHp() - before + taken) / one->getMaxHp() * 100.0f;  // percent of its HP that came back
        };
        const float tree = lived("fae", "fae_moon_post", 4.0f, 5, 0.0f);
        expect(std::abs(tree - 5.0f) < 0.3f, "under attack a tree regrows a quarter percent a second: " + std::to_string(tree));
        expect(lived("monster", "monster_larder", 9.0f, 4, 0.5f) == 0.0f, "a den gets nothing while it is hit every nine seconds");
        const float den = lived("monster", "monster_larder", 1.0f, 3, 14.0f);
        expect(std::abs(den - 5.0f) < 1.01f, "and one percent a second once ten have gone by: " + std::to_string(den));
        Scene scene("monster");
        const auto site = scene.building("monster_larder", { 1100.0f, 640.0f });
        scene.change([&] { site->beginConstruction(1000.0f, 10.0f); });
        const float hp = site->getHp();
        scene.wait(15.0f);
        expect(site->getHp() == hp, "a site does not heal by itself");
    }

    RefusalReason refusedMend(Scene& scene, const Building& one) {
        const auto lock = scene.sim.world().acquireReadLock();
        return BuildingMendSystem::mendRefusal(scene.sim.world(), one).reason;
    }

    void testButtons() {
        for (const auto& race : { kRaces[4], kRaces[5] }) {
            const std::string name = race.id;
            const auto& rule = registry().race(TypeId::intern(race.id))->buildingRepair;
            const bool remains = rule.kind == rts::core::data::BuildingRepairKind::Remains;
            Scene scene(race.id);
            const auto stock = [&] { return remains ? scene.bank().remains : scene.bank().mana; };
            const auto have = [&](const int count) { scene.have(1000, remains ? 1000 : count, remains ? count : 5); };
            const auto press = [&] { scene.sim.send(command::MendBuildingCommand()); };
            const auto house = scene.building(race.house, { 1100.0f, 640.0f });
            const float most = house->getMaxHp(), gift = most * rule.percent.toFloat() / 100.0f;
            scene.sim.select(house->entityId());

            have(rule.cost - 1);
            scene.hurt(*house, 0.5f);
            press();
            expect(house->getHp() == most * 0.5f && stock() == rule.cost - 1 && house->mend().restTicks == 0, name + ": too little is no repair, and no rest");
            expect(refusedMend(scene, *house) == (remains ? RefusalReason::NoRemains : RefusalReason::NotEnoughResources), name + ": and the button says so");
            have(rule.cost * 3);
            for (int i = 0; i < 5; ++i) press();
            expect(std::abs(house->getHp() - (most * 0.5f + gift)) < 0.01f && stock() == rule.cost * 2, name + ": five quick clicks are one repair");
            expect(refusedMend(scene, *house) == RefusalReason::MendRests, name + ": then it rests");
            // Another building has a rest of its own.
            const auto other = scene.building(race.house, { 1400.0f, 640.0f });
            scene.hurt(*other, 0.5f);
            expect(refusedMend(scene, *other) == RefusalReason::None, name + ": only this one");
            scene.wait(9.9f);
            press();
            expect(stock() == rule.cost * 2, name + ": for ten seconds");
            scene.wait(0.2f);
            scene.hurt(*house, 1.0f);
            press();
            expect(stock() == rule.cost * 2 && house->mend().restTicks == 0, name + ": a whole one costs nothing");
            scene.hurt(*house, 0.99f);
            press();
            expect(house->getHp() == most && stock() == rule.cost, name + ": what is too much is gone, at the full price");

            const auto site = scene.building(race.house, { 1700.0f, 640.0f });
            scene.change([&] { site->beginConstruction(1000.0f, 10.0f); });
            const auto enemy = scene.building(race.house, { 1700.0f, 1000.0f }, TeamId::Enemy);
            scene.hurt(*enemy, 0.5f);
            for (const auto& no : { site, enemy }) {
                scene.sim.select(no->entityId());
                press();
            }
            scene.sim.select(other->entityId());
            scene.change([&] { other->takeDamage(100000.0f, nullptr); });
            press();
            expect(stock() == rule.cost && site->getHp() < 11.0f && enemy->getHp() == enemy->getMaxHp() * 0.5f &&
                   other->getAction() == ActionType::Dead, name + ": sites, enemies and ruins are not for it");
        }
    }

    // The words of the button and of the line above it. No name of a text and no gap may be left in them.
    void testWords() {
        const auto plain = [](const std::string& words) {
            return !words.empty() && words.find('{') == std::string::npos && words.find("command.") == std::string::npos &&
                   words.find("building_repair") == std::string::npos && words.find("cost.") == std::string::npos;
        };
        for (const auto& race : kRaces) {
            Scene scene(race.id);
            scene.hurt(*scene.hall, 0.5f);
            const auto lock = scene.sim.world().acquireReadLock();
            const auto line = rts::core::manager::repairWay(registry().buildingOrDefault(scene.hall->typeId()));
            expect(plain(line), std::string(race.id) + ": " + line);
            expect(BuildingMendSystem::repairsBuildings(unitId(race.worker)) == registry().race(TypeId::intern(race.id))->buildingRepair.isByWorkers(),
                   std::string(race.id) + ": the button of its worker says whether it repairs");
            if (!registry().race(TypeId::intern(race.id))->buildingRepair.isByButton()) continue;
            const auto tooltip = rts::core::manager::mendTooltip(scene.sim.world(), *scene.hall, {});
            for (const auto& item : tooltip.costs) expect(plain(item.text), std::string(race.id) + ": " + item.text);
            for (const auto& item : tooltip.lines) expect(plain(item.text), std::string(race.id) + ": " + item.text);
            const auto gain = std::to_string(std::lround(BuildingMendSystem::mendGain(*scene.hall).toFloat()));
            expect(std::ranges::any_of(tooltip.lines, [&](const auto& item) { return item.text.find(gain) != std::string::npos; }),
                   std::string(race.id) + ": the button says what it would give");
        }
    }

    // ── Units ──

    bool near(const float a, const float b) { return std::abs(a - b) < 0.02f; }

    void testMedic() {
        Scene scene("human");
        const auto medic = scene.unit("human_medic", { 1000.0f, 1000.0f });
        const auto a = scene.unit("human_recruit", { 1080.0f, 1000.0f });
        const auto b = scene.unit("human_recruit", { 1000.0f, 1080.0f });
        const auto machine = scene.unit("human_trebuchet", { 920.0f, 1000.0f });
        const auto flyer = scene.unit("undead_bones", { 1000.0f, 920.0f });
        scene.change([&] { for (const auto& one : { a, b, machine, flyer }) one->setHp(20.0f); });
        scene.wait(2.2f);
        expect(near(a->getHp() + b->getHp(), 50.0f), "a medic heals one at a time, ten HP");
        scene.wait(4.0f);
        expect(near(a->getHp() + b->getHp(), 70.0f), "every two seconds");
        expect(machine->getHp() == 20.0f && flyer->getHp() == 20.0f, "neither machines nor the undead");

        scene.change([&] { a->setHp(20.0f); b->setHp(20.0f); medic->stop(); medic->holdPosition(); medic->setMp(60); });
        const int mp = medic->mp();
        const float before = b->getHp();
        scene.sim.select(medic->entityId());
        scene.sim.send(command::UseAbilityCommand(medic->abilityId(), a->getPosition()));
        scene.sim.tick(12);  // it takes 0.3 seconds to cast
        expect(a->getHp() >= 50.0f && b->getHp() <= before + 10.0f && medic->mp() <= mp - 22, "holy light gives one 30 HP at once: " +
               std::to_string(a->getHp()) + " " + std::to_string(b->getHp()) + " " + std::to_string(medic->mp()));
        expect(medic->cast().restTicks > 11 * 30, "and rests twelve seconds");
        scene.sim.send(command::UseAbilityCommand(medic->abilityId(), b->getPosition()));
        scene.sim.tick(12);
        expect(b->getHp() < 50.0f, "so there is no second one");
    }

    // Everything that gives HP back, tried on the undead. And what a save brings back is what was there.
    void testUndeadNeverHeal() {
        for (const auto id : registry().unitTypeIds()) {
            if (!id.str().starts_with("undead_")) continue;
            const auto& data = registry().unitOrDefault(id);
            expect(!data.canBeHealed && !data.drain.any() && !data.recovery.any(), std::string(id.str()) + " cannot be healed");
        }
        Scene scene("undead");
        scene.have(1000, 1000, 10);
        scene.building("monster_larder", { 1000.0f, 1120.0f });
        scene.building("undead_bone_setter", { 800.0f, 1000.0f });
        std::vector<std::shared_ptr<Unit>> own;
        float x = 940.0f;
        for (const char* id : { "undead_bones", "undead_duelist", "undead_giant", "undead_nightcount", "undead_cart", "undead_digger", "undead_ossuary" }) {
            own.push_back(scene.unit(id, { x, 1000.0f }));
            x += 30.0f;
        }
        scene.change([&] { for (const auto& one : own) one->setHp(30.0f); });
        const auto medic = scene.unit("human_medic", { 1000.0f, 900.0f });
        const auto pollen = scene.unit("fae_pollen", { 1040.0f, 900.0f });
        scene.unit("dwarf_fitter", { 1080.0f, 900.0f });
        scene.unit("dwarf_miner", { 1120.0f, 900.0f });
        scene.change([&] {
            pollen->setMp(200);
            pollen->beginCast({ 1040.0f, 1000.0f }, {}, false);
            for (const auto& one : own) {
                expect(one->heal(50.0f) == 0.0f && !medic->canHealTarget(one.get()), one->displayName() + " takes no HP");
            }
        });
        scene.sim.select(own[4]->entityId());
        scene.wait(9.0f);
        for (const auto& one : own) expect(one->getHp() == 30.0f, one->displayName() + " has " + std::to_string(one->getHp()) + " HP");
        scene.sim.send(command::SaveGameCommand());
        scene.sim.send(command::LoadGameCommand());
        const auto lock = scene.sim.world().acquireReadLock();
        const auto loaded = scene.sim.units(TeamId::Player, unitId("undead_giant"));
        expect(loaded.size() == 1 && loaded.front()->getHp() == 30.0f, "a save brings back no HP either");
    }

    void testMonstersRecover() {
        Scene scene("monster");
        const auto wolf = scene.unit("monster_wolf", { 1000.0f, 1000.0f });
        const auto troll = scene.unit("monster_troll", { 1200.0f, 1000.0f });
        const auto goblin = scene.unit("monster_burrower", { 1400.0f, 1000.0f });
        scene.change([&] { for (const auto& one : { wolf, troll, goblin }) one->takeDamage(one->getMaxHp() * 0.5f, nullptr); });
        const float a = wolf->getHp(), b = troll->getHp(), c = goblin->getHp();
        scene.wait(5.9f);
        expect(wolf->getHp() == a && troll->getHp() == b, "nothing for six seconds");
        scene.wait(4.2f);
        expect(near(wolf->getHp(), a + wolf->getMaxHp() * 0.02f), "then half a percent a second (" + std::to_string(wolf->getHp() - a) + ")");
        expect(near(goblin->getHp(), c + goblin->getMaxHp() * 0.02f), "workers too");
        expect(near(troll->getHp(), b + 24.0f), "a troll its own six, and nothing on top (" + std::to_string(troll->getHp() - b) + ")");
        scene.change([&] { wolf->takeDamage(2.0f, nullptr); });
        const float again = wolf->getHp();
        scene.wait(5.9f);
        expect(wolf->getHp() == again, "the next blow begins it anew");
    }

    // What the first blow of `id` on `victim` gives back, and what it took. The victim cannot strike back meanwhile.
    struct Drunk { float gained = 0.0f, taken = 0.0f; };
    Drunk drinks(const char* id, const char* victimId, const float hp = 0.0f, const bool shielded = false) {
        Scene scene("demon");
        const auto demon = scene.unit(id, { 1000.0f, 1000.0f });
        const auto victim = scene.unit(victimId, { 1070.0f, 1000.0f }, TeamId::Enemy);
        scene.change([&] {
            victim->holdPosition();
            if (hp > 0.0f) victim->setHp(hp);
            if (shielded) victim->receive(*registry().ability(TypeId::intern("rune_barrier")));
            victim->beStunned(10.0f);
            demon->setHp(10.0f);
            demon->attack(victim.get());
        });
        const float before = victim->getHp(), shield = victim->shield();
        scene.sim.tickUntil([&] { return victim->getHp() < before || victim->shield() < shield; }, 200);
        scene.sim.tick();
        return { demon->getHp() - 10.0f, before - victim->getHp() };
    }

    void testDemonsDrink() {
        const auto chain = drinks("demon_chain", "human_recruit");
        expect(chain.taken > 0.0f && near(chain.gained, std::min(5.0f, chain.taken * 0.15f)), "a blow gives 15 percent back: " + std::to_string(chain.gained) + " of " + std::to_string(chain.taken));
        const auto bow = drinks("demon_riftbow", "human_recruit");
        expect(bow.taken > 0.0f && near(bow.gained, std::min(5.0f, bow.taken * 0.08f)), "a shot 8 percent");
        const auto maw = drinks("demon_maw", "monster_troll");
        expect(maw.taken > 40.0f && near(maw.gained, 5.0f), "and never more than five HP");
        const auto last = drinks("demon_maw", "human_recruit", 4.0f);
        expect(near(last.gained, 0.6f), "of the last four HP only of those four (" + std::to_string(last.gained) + ")");
        expect(drinks("demon_chain", "human_recruit", 0.0f, true).gained == 0.0f, "nothing from a shield");
        expect(drinks("demon_chain", "human_citizen").gained == 0.0f, "nothing from a worker");
        expect(near(drinks("demon_chain", "undead_bones").gained, std::min(5.0f, drinks("demon_chain", "undead_bones").taken * 0.15f)),
               "but from every soldier, dead ones too");
        {
            Scene scene("demon");
            const auto demon = scene.unit("demon_chain", { 1000.0f, 1000.0f });
            const auto wall = scene.building("human_quarters", { 1110.0f, 1000.0f }, TeamId::Enemy);
            scene.change([&] { demon->setHp(10.0f); demon->attack(wall.get()); });
            scene.wait(4.0f);
            expect(wall->getHp() < wall->getMaxHp() && demon->getHp() == 10.0f, "nothing from a building");
        }
        // One shot into a crowd: all of it together is one drink, and it stays below the limit.
        {
            Scene scene("demon");
            const auto ray = scene.unit("demon_ashray", { 1000.0f, 1000.0f });
            std::vector<std::shared_ptr<Unit>> crowd;
            for (int i = 0; i < 3; ++i) crowd.push_back(scene.unit("monster_troll", { 1120.0f, 960.0f + 40.0f * static_cast<float>(i) }, TeamId::Enemy));
            scene.change([&] {
                for (const auto& one : crowd) one->holdPosition();
                ray->setHp(10.0f);
                ray->arrive();  // its first shot hits those beside the target too
                ray->attack(crowd[1].get());
            });
            const auto taken = [&] {
                float sum = 0.0f;
                for (const auto& one : crowd) sum += one->getMaxHp() - one->getHp();
                return sum;
            };
            scene.sim.tickUntil([&] { return taken() > 0.0f; }, 300);
            scene.sim.tick();
            expect(taken() > 63.0f && near(ray->getHp(), 15.0f), "a crowd gives five HP together (" + std::to_string(ray->getHp() - 10.0f) +
                   " of " + std::to_string(taken()) + ")");
        }
    }

    // ── Workers ──

    // One worker alone, from the first tick, for each race and both resources. And whatever left the ground is
    // paid, in somebody's hands or written down as lost.
    void testEverythingIsAccountedFor() {
        for (const auto& race : kRaces) {
            for (const int kind : { 0, 1 }) {
                const std::string name = std::string(race.id) + (kind ? " mana" : " gold");
                Scene scene(race.id, 0, 0, 260.0f, { kind });
                const auto node = scene.nodes().front();
                if (kind == 1) scene.building(race.mine, node->getPosition());
                std::vector<std::shared_ptr<Unit>> workers { scene.unit(race.worker, { 780.0f, 640.0f }) };
                scene.sim.tick();
                scene.sim.select(workers.front()->entityId());
                scene.sim.send(command::GatherCommand(node->getPosition()));
                const auto balance = [&](const std::string& when) {
                    const auto lock = scene.sim.world().acquireReadLock();
                    int carried = 0;
                    for (const auto& one : scene.sim.all<Unit>()) carried += one->runtimeState().carryingAmount;
                    const auto& players = scene.sim.world().record().players;
                    const auto mine = players.find(TeamId::Player);
                    const int wasted = mine == players.end() ? 0 : mine->second.goldWasted + mine->second.manaWasted;
                    const auto bank = scene.sim.economy(TeamId::Player);
                    const int gone = node->totalAmount() - node->remaining();
                    expect(gone == bank.gold + bank.mana + carried + wasted, name + ", " + when + ": " + std::to_string(gone) + " taken, " +
                           std::to_string(bank.gold + bank.mana) + " paid, " + std::to_string(carried) + " carried, " + std::to_string(wasted) + " lost");
                };
                scene.wait(20.0f);
                expect(scene.bank().gold + scene.bank().mana > 0, name + ": one worker is enough to begin");
                balance("at work");
                for (int i = 0; i < 2; ++i) workers.push_back(scene.unit(race.worker, { 780.0f, 700.0f + 40.0f * static_cast<float>(i) }));
                scene.gather({ workers[1], workers[2] }, *node);
                for (int i = 0; i < 12; ++i) {
                    scene.sim.tick(47);
                    balance("with three");
                }
                // One is sent away with whatever it has in its hands, and another one falls.
                scene.sim.select(workers[1]->entityId());
                scene.sim.send(command::MoveCommand({ 700.0f, 900.0f }));
                scene.change([&] { workers[2]->takeDamage(1000.0f, nullptr); });
                scene.sim.tick(3);
                balance("after a loss");
                scene.wait(3.0f);
                expect(workers[1]->getAction() != ActionType::Gather, name + ": who leaves sends nothing any more");
                scene.change([&] { node->setRemaining(node->totalAmount()); });
                // The last of it. A rest of 7 is less than any load.
                if (kind == 0) {
                    const int before = scene.bank().gold;
                    scene.change([&] { workers.front()->stop(); node->setRemaining(7); });
                    scene.gather({ workers.front() }, *node);
                    scene.wait(25.0f);
                    const int got = scene.bank().gold - before;
                    expect(got == (std::string(race.id) == "demon" ? 5 : 7), name + ": the last seven bring " + std::to_string(got));
                    expect(workers.front()->getAction() == ActionType::Idle, name + ": then there is nothing left to do");
                }
            }
        }
    }

    void testFixedWorkers() {
        for (const auto& race : { kRaces[2], kRaces[5] }) {
            const std::string name = race.id;
            Scene scene(race.id, 0, 0, 260.0f, { 0 });
            const auto node = scene.nodes().front();
            const auto a = scene.unit(race.worker, { 780.0f, 600.0f }), b = scene.unit(race.worker, { 780.0f, 680.0f }),
                       c = scene.unit(race.worker, { 780.0f, 740.0f });
            scene.gather({ a, b, c }, *node);
            scene.wait(4.0f);
            const auto at = a->getPosition();
            scene.wait(20.0f);
            expect(a->getPosition().distanceTo(at) < 1.0f, name + ": stays beside it");
            expect(node->reservedGathererCount() == 2 && c->isWaitingToGather(), name + ": and keeps its place, so a third has none");
            scene.sim.select(a->entityId());
            scene.sim.send(command::MoveCommand({ 700.0f, 900.0f }));
            scene.wait(3.0f);
            expect(!c->isWaitingToGather() && node->reservedGathererCount() == 2, name + ": until somebody leaves");
            // Without a hall there is nowhere to send it to.
            scene.change([&] { scene.hall->takeDamage(100000.0f, nullptr); });
            scene.sim.tick(5);
            const int gold = scene.bank().gold;
            scene.wait(8.0f);
            expect(scene.bank().gold == gold, name + ": nothing arrives without a hall");
        }
    }

    // Ticks one load takes at the resource.
    int ticksOfALoad(Scene& scene, const std::shared_ptr<Unit>& worker) {
        const auto digs = [&] { return worker->runtimeState().gatherPhase == Unit::GatherPhase::Gathering; };
        scene.sim.tickUntil([&] { return !digs(); }, 600);
        scene.sim.tickUntil(digs, 900);
        int ticks = 0;
        scene.sim.tickUntil([&] { ++ticks; return !digs(); }, 600);
        return ticks;
    }

    void testCrewsAndWarmTools() {
        const auto crew = [](const int size) {
            Scene scene("monster", 0, 0, 260.0f, { 1 });
            const auto node = scene.nodes().front();
            scene.building("monster_crystal_pit", node->getPosition());
            scene.sim.tick();
            std::vector<std::shared_ptr<Unit>> all;
            for (int i = 0; i < size; ++i) all.push_back(scene.unit("monster_burrower", { 780.0f, 580.0f + 50.0f * static_cast<float>(i) }));
            scene.gather(all, *node);
            scene.wait(15.0f);
            return ticksOfALoad(scene, all.front());
        };
        const int one = crew(1), two = crew(2), three = crew(3);
        expect(one >= 50 && one <= 51 && two >= 45 && two <= 46 && three >= 41 && three <= 42,
               "goblins dig at 90, 100 and 110 percent: " + std::to_string(one) + " " + std::to_string(two) + " " + std::to_string(three));

        Scene scene("dwarf", 0, 0, 260.0f, { 0, 0 });
        const auto nodes = scene.nodes();
        const auto miner = scene.unit("dwarf_miner", { 780.0f, 640.0f });
        scene.gather({ miner }, *nodes[0]);
        const int cold = ticksOfALoad(scene, miner);
        expect(!miner->isWarmedUp() && cold >= 45, "a miner begins with cold tools");
        scene.sim.tickUntil([&] { return miner->isWarmedUp(); }, 3000);
        expect(miner->runtimeState().workedTicks >= 300, "after ten seconds of work they are warm");
        const int warm = ticksOfALoad(scene, miner);
        expect(warm >= 37 && warm <= 39 && miner->isWarmedUp(), "and a fifth faster, trips or not: " + std::to_string(cold) + " to " + std::to_string(warm));
        scene.change([&] { miner->stop(); });
        scene.gather({ miner }, *nodes[0]);
        expect(!miner->isWarmedUp(), "whoever stops lets them get cold");
        scene.sim.tickUntil([&] { return miner->isWarmedUp(); }, 3000);
        scene.gather({ miner }, *nodes[1]);
        expect(!miner->isWarmedUp(), "so does another mine");
    }

    void testLaborers() {
        Scene scene("undead", 0, 0, 260.0f, { 0, 0 });
        const auto laborer = unitId("undead_laborer");
        const auto count = [&] { const auto lock = scene.sim.world().acquireReadLock(); return scene.sim.units(TeamId::Player, laborer).size(); };
        const auto digger = scene.unit("undead_digger", { 780.0f, 640.0f });
        scene.gather({ digger }, *scene.nodes().front());
        scene.wait(10.0f);
        expect(scene.bank().gold > 0 && scene.bank().remains == 0, "the undead begin without any remains");
        const auto call = [&] { scene.sim.select(digger->entityId()); scene.sim.send(command::CallLaborerCommand()); };
        call();
        expect(count() == 0, "and without them nobody comes");

        // Only one of the two things can be had for one.
        scene.hurt(*scene.hall, 0.5f);
        scene.have(0, 0, 1);
        call();
        scene.sim.select(scene.hall->entityId());
        scene.sim.send(command::MendBuildingCommand());
        expect(count() == 1 && scene.bank().remains == 0 && scene.hall->getHp() == scene.hall->getMaxHp() * 0.5f, "a hauler for it, and no repair");
        scene.have(0, 0, 1);
        scene.sim.send(command::MendBuildingCommand());
        call();
        expect(count() == 1 && scene.bank().remains == 0 && scene.hall->getHp() > scene.hall->getMaxHp() * 0.6f, "or a repair, and no hauler");

        scene.have(0, 0, 5);
        call();
        call();
        expect(count() == 2 && scene.bank().remains == 4, "two at the most");
        const auto one = [&] { const auto lock = scene.sim.world().acquireReadLock(); return scene.sim.units(TeamId::Player, laborer).front(); }();
        const auto foe = scene.unit("human_recruit", { 1300.0f, 900.0f }, TeamId::Enemy);
        expect(one->canGather() && !one->canBuild() && !one->canRepair() && !one->canAttackTarget(foe.get()) && !one->countsAsArmy(),
               "it only carries");
        const int gold = scene.bank().gold;
        scene.wait(10.0f);
        expect(one->getAction() == ActionType::Gather && scene.bank().gold > gold, "and goes to work by itself");
        scene.change([&] { one->takeDamage(1000.0f, nullptr); });
        scene.sim.tick();
        const auto onTheGround = [&] { const auto lock = scene.sim.world().acquireReadLock(); return scene.sim.world().remains().size(); };
        expect(count() == 1 && onTheGround() == 0, "it leaves nothing when it is killed");
        scene.wait(21.0f);
        expect(count() == 0 && onTheGround() == 0, "nor after thirty seconds");
        const auto lock = scene.sim.world().acquireReadLock();
        for (const auto& node : scene.sim.all<ResourceNode>()) expect(node->reservedGathererCount() <= 1, "and its place is free again");
    }

    // ── All of it, saved in the middle ──

    void testSavesGoOnTheSame() {
        for (const auto& race : kRaces) {
            const auto play = [&](const int savedAt) {
                Scene scene(race.id, 500, 500, 260.0f, { 0, 1 });
                std::vector<std::shared_ptr<ResourceNode>> nodes = scene.nodes();
                scene.building(race.mine, (nodes[0]->type() == ResourceNode::ResourceType::Mana ? nodes[0] : nodes[1])->getPosition());
                const auto house = scene.building(race.house, { 640.0f, 1000.0f });
                scene.hurt(*house, 0.4f);
                scene.have(500, 500, 6);
                for (int i = 0; i < 5; ++i) scene.unit(race.worker, { 780.0f, 560.0f + 45.0f * static_cast<float>(i) });
                for (int i = 0; i < 3; ++i) {
                    const float x = 1300.0f + 50.0f * static_cast<float>(i);
                    const auto mine = scene.unit(race.soldier, { x, 1300.0f });
                    scene.unit("monster_herder", { x, 1420.0f }, TeamId::Enemy);
                    scene.change([&] { mine->setHp(mine->getMaxHp() * 0.6f); });
                }
                const auto healer = scene.unit(std::string(race.id) == "fae" ? "fae_pollen" : "human_medic", { 1350.0f, 1240.0f });
                scene.change([&] { healer->setMp(100); });
                scene.sim.tick();
                const auto houseAt = house->getPosition();
                for (int tick = 0; tick < 900; ++tick) {
                    if (tick == 3) {
                        scene.sim.send(command::SelectCommand({ 760.0f, 540.0f }, { 800.0f, 660.0f }));
                        scene.sim.send(command::GatherCommand(nodes[0]->getPosition()));
                    }
                    if (tick == 4) {
                        scene.sim.send(command::SelectCommand({ 760.0f, 690.0f }, { 800.0f, 750.0f }));
                        scene.sim.send(command::RepairCommand(houseAt));
                    }
                    if (tick == 20) {
                        scene.sim.send(command::SelectCommand(houseAt, houseAt));
                        scene.sim.send(command::MendBuildingCommand());
                    }
                    if (tick == 30) {
                        scene.sim.send(command::SelectCommand({ 1340.0f, 1230.0f }, { 1360.0f, 1250.0f }));
                        scene.sim.send(command::UseAbilityCommand(TypeId::intern(std::string(race.id) == "fae" ? "life_blessing" : "holy_light"), { 1350.0f, 1300.0f }));
                    }
                    if (tick == 91) {
                        scene.sim.send(command::SelectCommand({ 760.0f, 500.0f }, { 1000.0f, 780.0f }));
                        scene.sim.send(command::CallLaborerCommand());
                    }
                    if (tick == savedAt) {
                        const auto before = scene.sim.worldHash();
                        scene.sim.send(command::SaveGameCommand());
                        scene.sim.send(command::LoadGameCommand());
                        expect(scene.sim.worldHash() == before, std::string(race.id) + ": loaded at tick " + std::to_string(savedAt) + ", the match is the saved one");
                        nodes = scene.nodes();
                    }
                    scene.sim.tick();
                }
                return scene.sim.worldHash();
            };
            const auto straight = play(-1);
            for (const int at : { 45, 140, 333, 610 }) {
                expect(play(at) == straight, std::string(race.id) + ": saved at tick " + std::to_string(at) + ", the match goes on the same");
            }
        }
    }

    // What a worker drops is written down before a save can miss it: whoever calls it off, a player between two
    // ticks or the computer at the end of one.
    void testDroppedLoadsAreInTheSave() {
        const auto carrying = [](const Unit& one) { return one.isReturningCargo() ? one.runtimeState().carryingAmount : 0; };
        const auto wasted = [](Scene& scene, const int player) {
            const auto lock = scene.sim.world().acquireReadLock();
            const auto& players = scene.sim.world().record().players;
            const auto found = players.find(player);
            return found == players.end() ? 0 : found->second.goldWasted;
        };
        {
            Scene scene("human", 0, 0, 260.0f, { 0 });
            const auto worker = scene.unit("human_citizen", { 780.0f, 640.0f });
            scene.sim.tick();
            scene.gather({ worker }, *scene.nodes().front());
            expect(scene.sim.tickUntil([&] { return carrying(*worker) > 0; }, 600), "it has something in its hands");
            const int load = carrying(*worker);
            scene.sim.select(worker->entityId());
            scene.sim.send(command::MoveCommand({ 700.0f, 900.0f }));
            scene.sim.send(command::SaveGameCommand());
            scene.sim.send(command::LoadGameCommand());
            expect(wasted(scene, TeamId::Player) == load, "a save right after the order knows of the lost load, not " +
                   std::to_string(wasted(scene, TeamId::Player)) + " of " + std::to_string(load));
        }
        {
            Scene scene("human", 0, 0, 260.0f, { 0 });
            const auto worker = scene.unit("monster_burrower", { 780.0f, 640.0f }, TeamId::Enemy);
            scene.sim.tick();
            scene.gather({ worker }, *scene.nodes().front());
            expect(scene.sim.tickUntil([&] { return carrying(*worker) > 0; }, 600), "the computer's worker has something in its hands");
            // Enough to build with, and nobody else to do it.
            scene.change([&] { scene.sim.world().setPlayerResources(TeamId::Enemy, { .gold = 2000, .mana = 2000 }); });
            bool late = false;
            for (int i = 0; i < 150 && wasted(scene, TeamId::Enemy) == 0 && !late; ++i) {
                scene.sim.tick();
                scene.change([&] { late = worker->takeSpilledResource().has_value(); });
            }
            expect(!late, "nothing is left to be written down after a tick");
            expect(wasted(scene, TeamId::Enemy) > 0, "the computer called its worker off with a load");
        }
    }

    // The new orders in a recording, from a map alone: a replay begins with a fresh match.
    void testReplays() {
        for (const auto& race : { kRaces[4], kRaces[5], kRaces[0], kRaces[2] }) {
            Scene scene(race.id, 2000, 2000, 260.0f, { 0, 0 });
            const auto send = [&](const auto& order) { scene.sim.send(order); };
            send(command::ToggleRecordCommand());
            const Vector2D hallAt { 640.0f, 640.0f };
            send(command::SelectCommand(hallAt, hallAt));
            send(command::TrainUnitCommand(-1, unitId(race.worker)));
            scene.sim.tick(500);
            send(command::SelectCommand({ 300.0f, 300.0f }, { 1000.0f, 1000.0f }));
            send(command::GatherCommand(Vector2D { 900.0f, 585.0f }));
            scene.sim.tick(400);
            send(command::CallLaborerCommand());
            send(command::SelectCommand(hallAt, hallAt));
            send(command::MendBuildingCommand());
            scene.sim.tick(300);
            const auto recorded = scene.sim.worldHash();
            const int gold = scene.bank().gold;
            send(command::ToggleRecordCommand());
            send(command::PlayReplayCommand());
            scene.sim.tick(1200);
            expect(gold > 1900 && scene.sim.worldHash() == recorded, std::string(race.id) + ": a replay ends in the same state");
        }
    }

    // A race with two ways, or with none that makes sense, does not load.
    // The real data with one repair changed, so that nothing else can be the reason for a refusal.
    void testWrongData() {
        const auto dir = g_dir / "wrong";
        std::filesystem::create_directories(dir);
        for (const auto& entry : std::filesystem::directory_iterator(rts::core::data::DataRoot)) {
            if (entry.path().extension() == ".json") {
                std::filesystem::copy_file(entry.path(), dir / entry.path().filename(), std::filesystem::copy_options::overwrite_existing);
            }
        }
        std::filesystem::copy(std::filesystem::path(rts::core::data::DataRoot) / "strings", dir / "strings",
                              std::filesystem::copy_options::recursive | std::filesystem::copy_options::overwrite_existing);
        json races;
        std::ifstream(dir / "races.json") >> races;
        const auto loads = [&](const char* repair) {
            races["races"][0]["buildingRepair"] = json::parse(repair);
            std::ofstream(dir / "races.json") << races;
            const bool ok = registry().loadFromDirectory(dir.string());
            registry().loadFromDirectory(rts::core::data::DataRoot);
            return ok;
        };
        for (const char* text : { R"({"kind": "workers", "hpPerSecond": 5, "hpPerGold": 1, "maxHelpers": 2})",
                                  R"({"kind": "regrow", "percentPerSecond": 0.25})" }) {
            expect(loads(text), std::string("taken: ") + text);
        }
        for (const char* text : { R"({"kind": "calm", "percentPerSecond": 1, "calmSeconds": 10, "hpPerGold": 5})", R"({"kind": "prayer"})",
                                  R"({"kind": "remains", "cost": 0, "percent": 15, "reuseSeconds": 10})", R"({"kind": "regrow"})",
                                  R"({"kind": "workers", "hpPerSecond": 5, "hpPerGold": 0.5, "maxHelpers": 2})",
                                  R"({"kind": "workers", "hpPerSecond": 5.5, "hpPerGold": 5, "maxHelpers": 2})",
                                  R"({"kind": "workers", "hpPerSecond": 5, "hpPerGold": 5, "maxHelpers": 0.5})",
                                  R"({"kind": "mana", "cost": 0.5, "percent": 10, "reuseSeconds": 10})" }) {
            expect(!loads(text), std::string("refused: ") + text);
        }
        std::error_code ec;
        std::filesystem::remove_all(dir, ec);
    }
}

int main(const int argc, char** argv) {
    if (!registry().loadFromDirectory(rts::core::data::DataRoot)) {
        std::cerr << "[rts_race_ways] FAIL: DataRegistry could not load data/\n";
        return 1;
    }
    g_dir = std::filesystem::temp_directory_path() / "rts_race_ways";
    std::filesystem::create_directories(g_dir);
    if (argc > 1 && std::string(argv[1]) == "--income") {
        // Distances from the hall to the resources, in world units.
        std::vector<float> distances;
        for (int i = 2; i < argc; ++i) distances.push_back(std::stof(argv[i]));
        if (distances.empty()) distances = { 200.0f, 260.0f, 320.0f, 380.0f };
        printIncome(distances);
        return 0;
    }
    testOneWayForEachRace();
    testWorkersShareARepair();
    testBuildingsThatHealByThemselves();
    testButtons();
    testWords();
    testMedic();
    testUndeadNeverHeal();
    testMonstersRecover();
    testDemonsDrink();
    testEverythingIsAccountedFor();
    testFixedWorkers();
    testCrewsAndWarmTools();
    testLaborers();
    testSavesGoOnTheSame();
    testDroppedLoadsAreInTheSave();
    testReplays();
    testWrongData();
    std::error_code ec;
    std::filesystem::remove_all(g_dir, ec);
    if (g_failures == 0) std::cout << "[rts_race_ways] all passed\n";
    return g_failures == 0 ? 0 : 1;
}

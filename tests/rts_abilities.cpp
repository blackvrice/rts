// tests/rts_abilities.cpp
//
// What units can do besides fighting (docs/17 chapter 2.5): the priest heals and the banner
// bearer makes the ones around it stronger. With the shipped data, and through saves and replays.

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>
#include <string>
#include <vector>

#include "core/command/LogicCommand.hpp"
#include "core/data/DataPaths.hpp"
#include "core/data/DataRegistry.hpp"
#include "sim/SimHarness.hpp"

namespace {
    using rts::core::model::ActionType;
    using rts::core::model::Building;
    using rts::core::model::Unit;
    using rts::core::model::Vector2D;
    using rts::test::buildingId;
    using rts::test::SimHarness;
    using rts::test::unitId;
    using UnitPtr = std::shared_ptr<Unit>;
    namespace TeamId = rts::core::model::TeamId;
    namespace command = rts::core::command;

    int g_failures = 0;

    void expect(const bool condition, const std::string& message) {
        if (!condition) {
            std::cerr << "[rts_abilities] FAIL: " << message << '\n';
            ++g_failures;
        }
    }

    const rts::core::data::DataRegistry& registry() { return rts::core::data::DataRegistry::global(); }
    float healOf(const char* id) { return registry().unitOrDefault(unitId(id)).healAmount; }

    std::filesystem::path g_dir;  // the maps, the saves and the replays

    // Two town halls far from the middle, where the tests place their units.
    rts::core::app::MatchConfig matchConfig(const char* map = "empty.json") {
        rts::core::app::MatchConfig config;
        config.mapPath = (g_dir / map).string();
        config.enemyAiPassive = true;
        config.recordReplay = false;
        config.saveDirectory = g_dir.string();
        return config;
    }

    struct Field {
        SimHarness sim { matchConfig() };

        // Hurt units get the given HP.
        UnitPtr add(const char* id, const float x, const float y, const float hp = 0.0f,
                    const int team = TeamId::Player) {
            const auto lock = sim.world().acquireWriteLock();
            auto unit = std::make_shared<Unit>(unitId(id));
            unit->setPosition({ x, y });
            unit->setTeamId(team);
            if (hp > 0.0f) unit->setHp(hp);
            sim.world().addElement(unit);
            return unit;
        }

        void order(const std::function<void()>& give) {
            const auto lock = sim.world().acquireWriteLock();
            give();
        }

        void run(const float seconds) { sim.tick(SimHarness::secondsToTicks(seconds)); }
        bool until(const std::function<bool()>& happened, const float seconds) {
            return sim.tickUntil(happened, SimHarness::secondsToTicks(seconds));
        }
    };

    float distance(const Unit& a, const Unit& b) {
        return std::hypot(a.getPosition().x - b.getPosition().x, a.getPosition().y - b.getPosition().y);
    }

    void testHealsThePlannedAmount() {
        Field field;
        const auto priest = field.add("priest", 1000, 1000);
        const auto knight = field.add("knight", 1100, 1000, 40.0f);
        const auto before = priest->getPosition();
        field.run(15.0f);
        // Ten in every second and a half, the first after a third of that.
        const float healed = knight->getHp() - 40.0f;
        expect(healOf("priest") == 10.0f && healed >= 90.0f && healed <= 110.0f,
               "the priest gives back 10 HP every 1.5 s (" + std::to_string(healed) + " in 15 s)");
        expect(priest->getPosition().x == before.x && priest->getPosition().y == before.y, "from where it stands");
        expect(field.until([&] { return knight->getHp() == knight->getMaxHp(); }, 60.0f), "until the friend is well");
        field.run(3.0f);
        expect(knight->getHp() == knight->getMaxHp() && priest->getAction() == ActionType::Idle,
               "and no more than that, then it rests");
    }

    void testHealsTheOneWorstOff() {
        Field field;
        const auto priest = field.add("priest", 1000, 1000);
        // The champion has more HP left than the archer has in all, but a smaller share of its own.
        const auto archer = field.add("archer", 1060, 1000, 40.0f);
        const auto champion = field.add("orc_champion", 1000, 1120, 60.0f);
        const float scratched = registry().unitOrDefault(unitId("warrior")).maxHp - 1.0f;
        const auto later = field.add("warrior", 940, 1000, scratched);
        field.until([&] { return champion->getHp() > 60.0f; }, 5.0f);
        expect(champion->getHp() == 70.0f && archer->getHp() == 40.0f && later->getHp() == scratched,
               "the smallest share of HP comes first");
        expect(field.until([&] { return later->getHp() == later->getMaxHp(); }, 120.0f) &&
               archer->getHp() == archer->getMaxHp() && champion->getHp() == champion->getMaxHp(),
               "and in the end everybody is well");
    }

    void testWhoCannotBeHealed() {
        Field field;
        const auto priest = field.add("priest", 1000, 1000, 30.0f);
        const auto machine = field.add("ballista", 1080, 1000, 50.0f);
        const auto enemy = field.add("warrior", 1600, 1600, 50.0f, TeamId::Enemy);
        std::shared_ptr<Building> house;
        field.order([&] {
            house = std::make_shared<Building>(buildingId("house"), Vector2D { 1000.0f, 1130.0f }, TeamId::Player);
            house->setHp(100.0f);
            field.sim.world().addElement(house);
        });
        field.run(6.0f);
        expect(machine->getHp() == 50.0f, "a machine is not healed");
        expect(house->getHp() == 100.0f, "nor is a building");
        expect(priest->getHp() == 30.0f, "nor the priest itself");
        expect(!priest->canHealTarget(enemy.get()), "nor an enemy");

        const auto second = field.add("priest", 1000, 920);
        expect(field.until([&] { return priest->getHp() == priest->getMaxHp(); }, 20.0f), "but another priest can");
        expect(!field.add("warrior", 1200, 1200, 10.0f)->canHealTarget(second.get()), "a warrior heals nobody");
    }

    // An idle priest goes to somebody it notices, not to one farther away or one on its way.
    void testWalksToTheWounded() {
        Field field;
        const auto priest = field.add("priest", 1000, 1000);
        const auto near = field.add("warrior", 1300, 1000, 60.0f);
        const auto far = field.add("warrior", 1000, 1500, 60.0f);
        expect(field.until([&] { return near->getHp() == near->getMaxHp(); }, 30.0f), "it walks to a wounded friend");
        expect(distance(*priest, *near) > 150.0f, "and stays at its range");
        expect(far->getHp() == 60.0f, "it does not see one 500 px away");

        Field other;
        const auto standing = other.add("priest", 1000, 1000);
        const auto passing = other.add("cavalry", 1250, 700, 20.0f);
        other.order([&] { passing->moveTo({ 1250.0f, 1700.0f }); });
        other.run(2.5f);
        const bool traveling = passing->getAction() == ActionType::Move;
        expect(traveling && distance(*standing, *passing) > 200.0f && standing->getPosition().x == 1000.0f,
               "it does not run after one that is on its way");
    }

    void testHealsBeforeItFights() {
        Field field;
        const auto priest = field.add("priest", 1000, 1000);
        const auto friendly = field.add("knight", 1000, 1100, 100.0f);
        // Stands where the priest reaches it. It cannot reach the priest, and nobody else fights.
        const auto enemy = field.add("orc_ram", 1170, 1000, 0.0f, TeamId::Enemy);
        field.order([&] { enemy->holdPosition(); friendly->holdPosition(); priest->attack(enemy.get()); });
        const float whole = enemy->getHp();
        const float blow = priest->getAttackDamage() * rts::core::data::damageMultiplier(
            priest->getWeaponType(), enemy->getArmorType()) - enemy->getArmor();
        field.until([&] { return friendly->getHp() == friendly->getMaxHp(); }, 60.0f);
        const float after = enemy->getHp();
        expect(friendly->getHp() == friendly->getMaxHp() && whole - after <= std::max(1.0f, blow) + 0.01f,
               "with an order to attack it heals first, after the blow it had begun at the most");
        field.run(4.0f);
        expect(enemy->getHp() < after && priest->attackTarget() == enemy.get(), "and then goes on with the order");

        // Hurt in the middle of the fight: the priest turns around once its swing is over.
        field.order([&] { friendly->setHp(friendly->getMaxHp() - 25.0f); });
        expect(field.until([&] { return friendly->getHp() == friendly->getMaxHp(); }, 8.0f), "it turns back to a friend");
        const float then = enemy->getHp();
        field.run(4.0f);
        expect(enemy->getHp() < then, "and to the enemy again");
    }

    void testOrdersGoOnAfterwards() {
        Field field;
        const auto priest = field.add("priest", 1000, 1000);
        const auto wounded = field.add("warrior", 1300, 1060, 90.0f);
        field.order([&] { priest->attackMove({ 1800.0f, 1000.0f }); });
        expect(field.until([&] { return wounded->getHp() == wounded->getMaxHp(); }, 20.0f), "an attack-move heals on the way");
        expect(field.until([&] { return priest->getPosition().x > 1780.0f; }, 20.0f), "and arrives");

        Field round;
        const auto guard = round.add("priest", 1000, 1000);
        const auto sick = round.add("warrior", 1200, 1060, 80.0f);
        round.order([&] { guard->patrol({ 1000.0f, 1000.0f }, { 1500.0f, 1000.0f }); });
        expect(round.until([&] { return sick->getHp() == sick->getMaxHp(); }, 20.0f), "so does a patrol");
        expect(round.until([&] { return guard->getPosition().x > 1450.0f; }, 20.0f) &&
               round.until([&] { return guard->getPosition().x < 1050.0f; }, 20.0f), "and it keeps walking to and fro");

        Field other;
        const auto mover = other.add("priest", 1000, 1000);
        const auto left = other.add("warrior", 1100, 1060, 60.0f);
        other.order([&] { mover->moveTo({ 1600.0f, 1000.0f }); });
        other.until([&] { return mover->getAction() != ActionType::Move; }, 20.0f);
        expect(mover->getPosition().x > 1590.0f && left->getHp() == 60.0f, "a move order is a move order");
    }

    void testHoldHealsInReachOnly() {
        Field field;
        const auto priest = field.add("priest", 1000, 1000);
        const auto near = field.add("warrior", 1120, 1000, 90.0f);
        const auto far = field.add("warrior", 1000, 1300, 90.0f);
        field.order([&] { priest->holdPosition(); });
        expect(field.until([&] { return near->getHp() == near->getMaxHp(); }, 20.0f), "on hold it heals who is in reach");
        field.run(4.0f);
        expect(far->getHp() == 90.0f && priest->getPosition().x == 1000.0f && priest->getPosition().y == 1000.0f,
               "and does not leave its place");
        expect(priest->getAction() == ActionType::Hold && !priest->attackTarget() &&
               priest->getAnimationAction() == ActionType::Hold, "it stops when the friend is well");
    }

    float bonusOf(const UnitPtr& unit) { return unit->attackBonus(); }

    void testAuraReachesFriendsNearby() {
        Field field;
        const auto bearer = field.add("orc_banner", 1000, 1000);
        const auto in = field.add("orc_warrior", 1155, 1000);
        const auto out = field.add("orc_warrior", 1000, 1170);
        const auto enemy = field.add("warrior", 1000, 900, 0.0f, TeamId::Enemy);
        field.order([&] { for (const auto& unit : { bearer, in, out, enemy }) unit->holdPosition(); });
        field.sim.tick();
        expect(bonusOf(in) == 2.0f && bonusOf(bearer) == 2.0f, "friends within 160 px hit for 2 more, the bearer too");
        expect(bonusOf(out) == 0.0f && bonusOf(enemy) == 0.0f, "others and enemies do not");
        const auto second = field.add("orc_banner", 1100, 900);
        field.order([&] { second->holdPosition(); });
        field.sim.tick();
        expect(bonusOf(in) == 2.0f && bonusOf(bearer) == 2.0f, "two banners are no better than one");
        field.order([&] { bearer->takeDamage(10000.0f, nullptr); });
        field.sim.tick();
        expect(bonusOf(in) == 2.0f, "the second one is still there");
        field.order([&] { second->takeDamage(10000.0f, nullptr); });
        field.sim.tick();
        expect(bonusOf(in) == 0.0f, "without a bearer it is over");
    }

    // The bonus counts before the armor type does, and for arrows and spells as well.
    void testAuraAddsToEveryHit() {
        const auto firstHit = [](const char* attacker, const char* victim, const bool banner) {
            Field field;
            const float gap = registry().unitOrDefault(unitId(attacker)).attackRange * 0.8f;
            const auto striker = field.add(attacker, 1000, 1000);
            const auto struck = field.add(victim, 1000 + gap, 1000, 0.0f, TeamId::Enemy);
            if (banner) field.add("orc_banner", 860, 1000);
            field.order([&] { struck->holdPosition(); striker->holdPosition(); });
            field.until([&] { return struck->getHp() < struck->getMaxHp(); }, 5.0f);
            return struck->getMaxHp() - struck->getHp();
        };
        for (const auto* attacker : { "orc_warrior", "orc_slinger", "orc_shaman" }) {
            for (const auto* victim : { "warrior", "catapult" }) {
                const auto& data = registry().unitOrDefault(unitId(attacker));
                const auto& target = registry().unitOrDefault(unitId(victim));
                const float share = rts::core::data::damageMultiplier(data.weaponType, target.armorType);
                const float without = firstHit(attacker, victim, false);
                const float with = firstHit(attacker, victim, true);
                expect(without > 0.0f && std::abs(with - without - 2.0f * share) < 0.01f, std::string(attacker) + " hits " + victim +
                       " for " + std::to_string(without) + " and with a banner for " + std::to_string(with));
            }
        }
    }

    // Both abilities reach the units of an ally, and not those of the other side.
    void testAlliesShareThem() {
        namespace model = rts::core::model;
        auto config = matchConfig();
        config.players = {
            { 1, 1, model::PlayerController::Human, model::defaultPlayerColor(1), false },
            { 2, 2, model::PlayerController::Human, model::defaultPlayerColor(2), false },
            { 3, 1, model::PlayerController::Human, model::defaultPlayerColor(3), false }
        };
        Field field { SimHarness(config) };
        field.add("priest", 1000, 1000);
        field.add("orc_banner", 1000, 1080);
        const auto ally = field.add("warrior", 1100, 1000, 60.0f, 3);
        const auto enemy = field.add("warrior", 1000, 1240, 60.0f, 2);
        field.order([&] { ally->holdPosition(); enemy->holdPosition(); });
        field.sim.tick();
        expect(ally->attackBonus() == 2.0f && enemy->attackBonus() == 0.0f, "an ally has the banner's bonus");
        expect(field.until([&] { return ally->getHp() > 60.0f; }, 5.0f), "and is healed");
    }

    // A fight with both of them, as an army on attack-move meets another.
    std::vector<UnitPtr> battle(Field& field) {
        std::vector<UnitPtr> units;
        for (int i = 0; i < 6; ++i) {
            const float y = 900.0f + 64.0f * static_cast<float>(i);
            units.push_back(field.add(i % 3 == 2 ? "priest" : "warrior", i % 3 == 2 ? 820.0f : 900.0f, y));
            units.push_back(field.add(i == 2 ? "orc_banner" : "orc_warrior", 1300.0f, y, 0.0f, TeamId::Enemy));
        }
        field.order([&] {
            for (const auto& unit : units) {
                unit->attackMove({ unit->getTeamId() == TeamId::Player ? 1300.0f : 900.0f, unit->getPosition().y });
            }
        });
        return units;
    }

    void testSavedInTheMiddle() {
        for (const float seconds : { 3.0f, 5.0f, 7.3f }) {
            Field field;
            const auto units = battle(field);
            field.run(seconds);
            field.sim.send(command::SaveGameCommand());
            const auto saved = field.sim.worldHash();
            Field loaded;
            loaded.sim.send(command::LoadGameCommand());
            expect(loaded.sim.worldHash() == saved, "a save in the middle of a fight comes back the same");
            bool same = true, healing = false;
            for (int i = 0; i < 600 && same; ++i) {
                field.sim.tick();
                loaded.sim.tick();
                same = field.sim.worldHash() == loaded.sim.worldHash();
                for (const auto& unit : units) healing = healing || unit->isHealing();
            }
            expect(same, "and goes on the same way (saved after " + std::to_string(seconds) + " s)");
            expect(healing, "with somebody healed after the save");
        }
    }

    // The orders of a player with a priest and a banner bearer, played again.
    void testReplayed() {
        constexpr int kTicks = 900;
        SimHarness sim(matchConfig("armies.json"));
        sim.send(command::ToggleRecordCommand());  // restarts the match and records
        std::vector<rts::core::ecs::EntityId> own;
        {
            const auto lock = sim.world().acquireReadLock();
            for (const auto& unit : sim.all<Unit>()) {
                if (unit->getTeamId() == TeamId::Player) own.push_back(unit->entityId());
            }
        }
        for (const auto id : own) {
            sim.select(id);
            sim.send(command::AttackMoveCommand(-1, { 1400.0f, 1000.0f }));
        }
        bool healed = false, stronger = false;
        for (int i = 0; i < kTicks; ++i) {
            sim.tick();
            const auto lock = sim.world().acquireReadLock();
            for (const auto& unit : sim.all<Unit>()) {
                healed = healed || unit->isHealing();
                stronger = stronger || (!unit->aura().any() && unit->attackBonus() > 0.0f);
            }
        }
        const auto recorded = sim.worldHash();
        sim.send(command::ToggleRecordCommand());  // stop and save
        expect(healed && stronger, "both abilities were used in the recorded match");

        SimHarness viewer(matchConfig());
        viewer.send(command::PlayReplayCommand());
        viewer.tick(kTicks);
        expect(viewer.worldHash() == recorded, "a replay ends where the match did");
    }

    // Numbers that make no sense are refused as a whole. Changes the shipped data, so it comes last.
    void testDataIsChecked() {
        const auto dir = g_dir / "data";
        std::filesystem::create_directories(dir);
        std::ofstream(dir / "units.json") << R"({ "units": [
            { "id": "medic", "heal": { "amount": 4 } },
            { "id": "drummer", "aura": { "radius": 100, "attack": 3 } },
            { "id": "poisoner", "heal": { "amount": -4 } },
            { "id": "point", "aura": { "radius": 0, "attack": 3 } },
            { "id": "idle_banner", "aura": { "radius": 100 } } ] })";
        rts::core::data::DataRegistry::global().loadFromDirectory(dir.string());
        const auto known = [](const char* id) { return registry().unit(unitId(id)) != nullptr; };
        expect(known("medic") && known("drummer") && healOf("medic") == 4.0f &&
               registry().unitOrDefault(unitId("drummer")).aura.radius == 100.0f &&
               registry().unitOrDefault(unitId("drummer")).aura.attackBonus == 3.0f, "the abilities are read from the data");
        expect(!known("poisoner") && !known("point") && !known("idle_banner"), "and what cannot work is left out");
    }
}

int main() {
    rts::core::data::DataRegistry::global().loadFromDirectory(std::string(rts::core::data::DataRoot));
    rts::test::loadOldHumans();
    g_dir = std::filesystem::temp_directory_path() / "rts_abilities";
    std::filesystem::create_directories(g_dir);
    const std::string field = R"({ "width": 80, "height": 80, "tileSize": 32, "resources": [],
        "buildings": [ { "type": "town_hall", "team": "player", "x": 200, "y": 2300 },
                       { "type": "town_hall", "team": "enemy", "x": 2300, "y": 200 } ],
        "units": [ )";
    std::ofstream(g_dir / "empty.json") << field << "] }";
    std::ofstream(g_dir / "armies.json") << field << R"(
        { "type": "warrior", "team": "player", "x": 900, "y": 960 },
        { "type": "warrior", "team": "player", "x": 900, "y": 1040 },
        { "type": "priest", "team": "player", "x": 820, "y": 1000 },
        { "type": "orc_banner", "team": "player", "x": 840, "y": 1080 },
        { "type": "orc_warrior", "team": "enemy", "x": 1400, "y": 960 },
        { "type": "orc_warrior", "team": "enemy", "x": 1400, "y": 1040 } ] })";

    testHealsThePlannedAmount();
    testHealsTheOneWorstOff();
    testWhoCannotBeHealed();
    testWalksToTheWounded();
    testHealsBeforeItFights();
    testOrdersGoOnAfterwards();
    testHoldHealsInReachOnly();
    testAuraReachesFriendsNearby();
    testAuraAddsToEveryHit();
    testAlliesShareThem();
    testSavedInTheMiddle();
    testReplayed();
    testDataIsChecked();

    std::error_code ec;
    std::filesystem::remove_all(g_dir, ec);
    if (g_failures == 0) {
        std::cout << "[rts_abilities] all checks passed\n";
        return 0;
    }
    std::cerr << "[rts_abilities] " << g_failures << " check(s) failed\n";
    return 1;
}

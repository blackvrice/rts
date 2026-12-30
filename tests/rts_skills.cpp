// tests/rts_skills.cpp
//
// The abilities that cost MP (docs/19 chapter 4, ADR-0030): what casting asks for and costs, what each of
// them does, what may lie on a unit together, and who casts without being told to.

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
#include <vector>

#include <nlohmann/json.hpp>

#include "core/data/DataPaths.hpp"
#include "../src/core/model/UnitParts.hpp"
#include "game/game/CommandTooltip.hpp"
#include "game/game/systems/AbilitySystem.hpp"
#include "sim/SimHarness.hpp"

namespace {
    using nlohmann::json;
    using rts::core::manager::AbilitySystem;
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

    int g_failures = 0;
    std::filesystem::path g_dir;

    void expect(const bool condition, const std::string& message) {
        if (!condition) {
            std::cerr << "[rts_skills] FAIL: " << message << '\n';
            ++g_failures;
        }
    }
    bool near(const float a, const float b) { return std::abs(a - b) < 0.01f; }

    rts::core::data::DataRegistry& registry() { return rts::core::data::DataRegistry::global(); }
    TypeId skill(const char* id) { return TypeId::intern(id); }

    rts::core::app::MatchConfig match(const bool aiPassive) {
        const json map { { "width", 160 }, { "height", 160 }, { "tileSize", 16 },
                         { "startResources", { { "player", { { "gold", 5000 }, { "mana", 5000 } } } } },
                         { "buildings", { { { "start_role", "main_building" }, { "team", "player" }, { "x", 320 }, { "y", 320 } },
                                          { { "start_role", "main_building" }, { "team", "enemy" }, { "x", 2300 }, { "y", 2300 } } } },
                         { "units", json::array() }, { "resources", json::array() } };
        rts::core::app::MatchConfig config;
        config.mapPath = (g_dir / "skills.json").string();
        std::ofstream(config.mapPath) << map.dump();
        config.enemyAiPassive = aiPassive;
        config.recordReplay = false;
        config.saveDirectory = g_dir.string();
        return config;
    }

    struct Scene {
        explicit Scene(const bool aiPassive = true) : sim(match(aiPassive)) {}

        UnitPtr unit(const char* id, const Vector2D& at, const int team = TeamId::Player) {
            const auto lock = sim.world().acquireWriteLock();
            auto made = std::make_shared<Unit>(unitId(id));
            made->setPosition(at);
            made->setTeamId(team);
            sim.world().addElement(made);
            return made;
        }
        // One that has all the MP there can be.
        UnitPtr caster(const char* id, const Vector2D& at, const int team = TeamId::Player) {
            auto made = unit(id, at, team);
            change([&] { made->setMp(made->ability()->mpMost); });
            return made;
        }
        // Stands there without a weapon that reaches anybody, and with HP enough for a long test.
        UnitPtr dummy(const char* id, const Vector2D& at, const int team = TeamId::Enemy) {
            auto made = unit(id, at, team);
            change([&] { made->holdPosition(); });
            return made;
        }
        void change(const std::function<void()>& what) {
            const auto lock = sim.world().acquireWriteLock();
            what();
        }
        void select(const std::vector<UnitPtr>& own) {
            sim.select(own.front()->entityId());
            for (std::size_t i = 1; i < own.size(); ++i) {
                const auto at = own[i]->getPosition();
                sim.send(command::SelectCommand({ at.x - 4, at.y - 4 }, { at.x + 4, at.y + 4 }, true));
            }
        }
        void cast(const std::vector<UnitPtr>& own, const Vector2D& at) {
            select(own);
            sim.send(command::UseAbilityCommand(own.front()->abilityId(), at));
        }
        // Until it is done, or called off.
        void castNow(const UnitPtr& own, const Vector2D& at) {
            cast({ own }, at);
            sim.tickUntil([&] { return !own->isCasting(); }, 60);
        }
        RefusalReason refusal(const UnitPtr& own, const Vector2D& at) {
            const auto lock = sim.world().acquireReadLock();
            return AbilitySystem::refusalAt(sim.world(), *own, at).reason;
        }
        void wait(const float seconds) { sim.tick(SimHarness::secondsToTicks(seconds)); }

        SimHarness sim;
    };

    // What the player's fighters are measured by, without them fighting: how long one swing takes.
    float hit(const UnitPtr& on, const float amount, const rts::core::data::HitKind& kind = { .aimed = true }) {
        const float before = on->getHp();
        on->sufferDamage(amount, nullptr, kind);
        return before - on->getHp();
    }

    void testMp() {
        Scene scene;
        const auto knight = scene.unit("human_knight", { 1000, 1000 });
        const auto mage = scene.unit("human_mage", { 1100, 1000 });
        const auto golem = scene.unit("dwarf_rune_golem", { 1200, 1000 });
        const auto recruit = scene.unit("human_recruit", { 1300, 1000 });
        expect(knight->mp() == 50 && mage->mp() == 50 && golem->mp() == 75, "what each grade begins with");
        expect(!recruit->ability() && recruit->mp() == 0, "and those without an ability have none");
        scene.sim.tick(300);
        expect(knight->cast().mpParts == 50 * 300 + 6 * 300 && mage->cast().mpParts == 50 * 300 + 8 * 300 &&
               golem->cast().mpParts == 75 * 300 + 10 * 300, "each regains its own share in every tick");
        scene.change([&] { knight->setMp(100); });
        scene.wait(1.0f);
        expect(knight->mp() == 100, "but never more than there can be");
        scene.cast({ recruit }, { 1300, 1000 });
        expect(scene.refusal(recruit, { 1300, 1000 }) == RefusalReason::CannotCastNow, "who has no ability cannot cast");
    }

    void testCastingCosts() {
        Scene scene;
        const auto knight = scene.caster("human_knight", { 1000, 1000 });
        const auto friendly = scene.dummy("human_recruit", { 1100, 1000 }, TeamId::Player);
        const auto far = scene.dummy("human_recruit", { 1161, 1000 }, TeamId::Player);
        const auto foe = scene.dummy("human_recruit", { 1000, 1130 });
        const auto worker = scene.unit("human_citizen", { 940, 1000 });
        scene.sim.tick();
        const auto cry = skill("battle_cry");
        scene.cast({ knight }, knight->getPosition());
        expect(knight->isCasting() && knight->mp() == 100 && !friendly->hasEffect(cry), "it only prepares at first, for nothing");
        scene.sim.tick(8);
        expect(knight->isCasting() && !friendly->hasEffect(cry), "0.3 seconds are nine ticks");
        scene.sim.tick();
        expect(!knight->isCasting() && knight->mp() == 40, "and then it pays, once");
        expect(knight->hasEffect(cry) && friendly->hasEffect(cry), "friends near it and it itself are the faster for it");
        expect(!far->hasEffect(cry) && !foe->hasEffect(cry) && !worker->hasEffect(cry), "but nobody out of its reach, no enemy and no worker");
        expect(scene.refusal(knight, {}) == RefusalReason::AbilityRests, "it has to rest");
        const int ticks = friendly->effects().front().ticks;
        scene.sim.tick(ticks - 1);
        expect(friendly->hasEffect(cry), "it lasts to the last tick");
        scene.sim.tick();
        expect(!friendly->hasEffect(cry), "and no longer");
        scene.change([&] { knight->setMp(59); });
        scene.sim.tick(knight->cast().restTicks);
        scene.change([&] { knight->setMp(59); });
        expect(scene.refusal(knight, {}) == RefusalReason::NotEnoughMp, "one MP short is too little");
        scene.change([&] { knight->setMp(60); });
        expect(scene.refusal(knight, {}) == RefusalReason::None, "and all of it enough");
    }

    void testWhatCallsItOff() {
        Scene scene;
        const auto cry = skill("battle_cry");
        const auto knight = scene.caster("human_knight", { 1000, 1000 });
        const auto begin = [&] {
            scene.change([&] { knight->callOffCast(); knight->setMp(100); });
            scene.cast({ knight }, knight->getPosition());
            scene.sim.tick(3);
            expect(knight->isCasting(), "it prepares");
        };
        begin();
        scene.sim.send(command::MoveCommand({ 1200, 1000 }));
        scene.sim.tick(10);
        expect(!knight->hasEffect(cry) && knight->mp() == 100 && knight->getPosition().x > 1000, "an order to go calls it off for nothing");
        scene.sim.send(command::StopCommand(-1));
        begin();
        scene.sim.send(command::MoveCommand({ 1400, 1000 }, true));
        scene.sim.tick(8);
        expect(knight->hasEffect(cry), "one that is queued behind it does not");
        scene.sim.send(command::StopCommand(-1));
        scene.sim.tick(knight->cast().restTicks);
        begin();
        scene.change([&] { knight->beStunned(1.0f); });
        scene.sim.tick(12);
        expect(!knight->hasEffect(cry) && knight->mp() == 100 && knight->cast().restTicks == 0, "neither does it cast stunned, or pay");
        scene.wait(4.0f);
        begin();
        scene.change([&] { knight->receive(*registry().ability(skill("mana_seal"))); });
        scene.sim.tick(12);
        expect(!knight->hasEffect(cry) && knight->mp() == 100, "nor silenced");
        expect(scene.refusal(knight, {}) == RefusalReason::Silenced, "which it is told");

        // It goes on with what it was doing.
        Scene walk;
        const auto mage = walk.caster("human_mage", { 1000, 1000 });
        walk.dummy("human_recruit", { 1100, 1200 });
        walk.sim.select(mage->entityId());
        walk.sim.send(command::MoveCommand({ 1300, 1000 }));
        walk.sim.tick(5);
        const float x = mage->getPosition().x;
        walk.sim.send(command::UseAbilityCommand(mage->abilityId(), { 1100, 1200 }));
        walk.sim.tick(8);
        expect(near(mage->getPosition().x, x), "it stands still while it prepares");
        walk.sim.tick(30);
        expect(mage->cast().restTicks > 0 && mage->getPosition().x > x + 20, "and then walks on to where it was going");
    }

    void testTargets() {
        Scene scene;
        const auto chain = scene.caster("demon_chain", { 1000, 1000 });
        const auto foe = scene.dummy("human_recruit", { 1120, 1000 });
        const auto away = scene.dummy("human_recruit", { 1000, 1170 });
        const auto bird = scene.dummy("human_skyguard", { 900, 1000 });
        const auto friendly = scene.dummy("demon_chain", { 1000, 900 }, TeamId::Player);
        const auto digger = scene.unit("human_citizen", { 920, 920 }, TeamId::Enemy);
        scene.sim.tick();
        const auto why = [&](const UnitPtr& target) { return scene.refusal(chain, target->getPosition()); };
        expect(why(foe) == RefusalReason::None, "an enemy on the ground can be bound");
        expect(why(away) == RefusalReason::TooFarToCast, "not one that is too far away");
        expect(why(bird) == RefusalReason::NoTargetForAbility, "nor a flyer");
        expect(why(friendly) == RefusalReason::NoTargetForAbility, "nor a friend");
        expect(why(digger) == RefusalReason::NoTargetForAbility, "nor a worker");
        expect(scene.refusal(chain, { 1060, 1060 }) == RefusalReason::NoTargetForAbility, "nor the bare ground");

        scene.cast({ chain }, foe->getPosition());
        scene.sim.tick(3);
        scene.change([&] { foe->setPosition({ 1170, 1000 }); });
        scene.sim.tick(10);
        expect(!foe->isRooted() && chain->mp() >= 100, "who has got away by then is not bound, and it costs nothing");
        scene.change([&] { foe->setPosition({ 1120, 1000 }); });
        scene.cast({ chain }, foe->getPosition());
        scene.sim.tick(3);
        scene.change([&] { foe->sufferDamage(9999, nullptr, {}); });
        scene.sim.tick(10);
        expect(chain->mp() >= 100 && !chain->isCasting(), "nor does it cost anything when the target dies");

        // Behind the fog.
        const auto mage = scene.caster("human_mage", { 1500, 1500 });
        expect(scene.refusal(mage, { 1600, 1500 }) == RefusalReason::UnseenTarget, "it has to be seen");
    }

    void testOneOfManyCasts() {
        Scene scene;
        const auto near1 = scene.caster("human_mage", { 1000, 1000 });
        const auto near2 = scene.caster("human_mage", { 1000, 1040 });
        const auto poor = scene.unit("human_mage", { 1050, 1020 });
        const Vector2D spot { 1150, 1000 };
        scene.dummy("human_recruit", spot);
        scene.sim.tick();
        scene.cast({ near1, near2, poor }, spot);
        expect(near1->isCasting() && !near2->isCasting() && !poor->isCasting(), "only the nearest one that can does it");
        scene.sim.send(command::UseAbilityCommand(near1->abilityId(), spot));
        expect(near2->isCasting() && !poor->isCasting(), "the next order goes to the next one");
        scene.sim.tick(12);
        expect(near1->mp() < 200 && near2->mp() < 200 && poor->mp() >= 50, "and everybody pays for their own");
    }

    void testHumans() {
        Scene scene;
        // Fighters strike faster, and the swing they are in as well.
        const auto fighter = scene.unit("human_knight", { 1000, 1000 });
        scene.change([&] { fighter->receive(*registry().ability(skill("battle_cry"))); });
        const auto count = [](Scene& in, const UnitPtr& by, const UnitPtr& on, const int ticks) {
            int blows = 0;
            float hp = on->getHp();
            for (int i = 0; i < ticks; ++i) {
                in.sim.tick();
                if (on->getHp() < hp) ++blows;
                in.change([&] { on->setHp(on->getMaxHp()); by->setHp(by->getMaxHp()); });
                hp = on->getHp();
            }
            return blows;
        };
        const auto blowsWith = [&](const char* effect, const char* by) {
            Scene duel;
            const auto one = duel.unit(by, { 1000, 1000 });
            const auto other = duel.dummy("human_shield", { 1060, 1000 });
            duel.sim.select(one->entityId());
            duel.sim.send(command::AttackCommand(other->getPosition(), false, other->entityId()));
            duel.sim.tick(60);
            duel.change([&] { if (effect) one->receive(*registry().ability(skill(effect))); });
            return count(duel, one, other, 170);
        };
        // 1.2 seconds are 36 ticks; 20 % more is 30.
        const int usual = blowsWith(nullptr, "human_knight"), fast = blowsWith("battle_cry", "human_knight");
        const int slow = blowsWith("dirge_of_death", "human_knight");
        expect(usual >= 4 && usual <= 5 && fast >= 5 && fast <= 6 && fast > slow && slow <= 4 && slow >= 3,
               "blows in 170 ticks: " + std::to_string(usual) + ", faster " + std::to_string(fast) + ", slower " + std::to_string(slow));

        // Silence reaches everybody at the place, and ends what they prepare.
        Scene seal;
        const auto mage = seal.caster("human_mage", { 1000, 1000 });
        const auto cantor = seal.caster("undead_cantor", { 1150, 1000 }, TeamId::Enemy);
        const auto outside = seal.caster("undead_cantor", { 1150, 1110 }, TeamId::Enemy);
        seal.sim.tick();
        seal.change([&] { cantor->beginCast({ 1000, 1000 }, {}, false); });
        seal.change([&] { mage->beginCast({ 1150, 1000 }, {}, false); });
        // Both would be done in the same tick. The lower id is first.
        seal.sim.tick(9);
        expect(cantor->isSilenced() && !cantor->isCasting() && cantor->mp() == 200, "it is silenced before it is done");
        expect(!outside->isSilenced(), "but not the one 110 away");
        // The tick that brings it is the first of the 120.
        seal.sim.tick(118);
        expect(cantor->isSilenced(), "for four seconds");
        seal.sim.tick(1);
        expect(!cantor->isSilenced(), "and not longer");

        // The draught takes off what enemies did, not what the unit chose itself.
        Scene cure;
        const auto healer = cure.caster("human_alchemist", { 1000, 1000 });
        const auto troubled = cure.dummy("human_recruit", { 1100, 1000 }, TeamId::Player);
        cure.sim.tick();
        cure.change([&] {
            for (const char* id : { "mana_seal", "binding_chain", "abyssal_brand", "dirge_of_death", "weak_spot", "blood_rage", "battle_cry" }) {
                troubled->receive(*registry().ability(skill(id)));
            }
            troubled->beStunned(3.0f);
        });
        const float hp = troubled->getHp() - 10.0f;
        cure.change([&] { troubled->setHp(hp); });
        cure.castNow(healer, { 1100, 1000 });
        expect(!troubled->isSilenced() && !troubled->isRooted() && !troubled->isStunned() && !troubled->needsCleansing() &&
               troubled->effects().size() == 2, "everything harmful is gone and nothing else");
        expect(troubled->getHp() <= hp + 1.0f, "but not the wounds");
        expect(!troubled->canBeStunned(), "and nobody stuns it again at once");
        cure.change([&] { troubled->beStunned(1.0f); });
        expect(!troubled->isStunned(), "as they would try");
    }

    void testMonsters() {
        Scene scene;
        const auto herder = scene.caster("monster_herder", { 1000, 1000 });
        const auto spider = scene.caster("monster_spider", { 1000, 1300 });
        scene.sim.tick();
        const float armor = herder->getArmor();
        scene.castNow(herder, {});
        expect(near(herder->getArmor(), armor - 1.0f), "rage costs a point of armor, below zero too");
        scene.change([&] { herder->cleanse(); });
        expect(herder->hasEffect(skill("blood_rage")), "which no draught takes off");

        const auto walker = scene.dummy("human_recruit", { 1150, 1300 });
        const auto bird = scene.dummy("human_skyguard", { 1130, 1330 });
        const float speed = walker->getMoveSpeed(), flight = bird->getMoveSpeed();
        scene.sim.tick();
        scene.castNow(spider, { 1150, 1300 });
        scene.sim.tick();
        expect(near(walker->getMoveSpeed(), speed * 0.5f), "the web halves the speed of who is on it");
        expect(near(bird->getMoveSpeed(), flight), "but not of flyers");
        scene.change([&] { walker->setPosition({ 1150, 1410 }); });
        scene.sim.tick();
        expect(near(walker->getMoveSpeed(), speed), "and only while it is there");
        scene.change([&] { walker->setPosition({ 1150, 1300 }); spider->sufferDamage(9999, nullptr, {}); });
        scene.sim.tick(5);
        expect(near(walker->getMoveSpeed(), speed * 0.5f), "it stays when the spider is dead");
        scene.wait(5.1f);
        expect(near(walker->getMoveSpeed(), speed) && std::as_const(scene.sim.world()).zones().empty(), "for five seconds");

        const auto troll = scene.caster("monster_troll", { 1000, 1600 });
        const auto a = scene.dummy("human_recruit", { 1090, 1600 });
        const auto b = scene.dummy("human_recruit", { 1000, 1720 });
        scene.sim.tick();
        scene.cast({ troll }, {});
        scene.sim.tick(17);
        expect(!a->isStunned(), "the slam needs longer to prepare");
        scene.sim.tick(1);
        expect(a->isStunned() && !b->isStunned() && !troll->isStunned(), "and then stuns the enemies around");
        scene.wait(1.25f);
        expect(!a->isStunned() && !a->canBeStunned(), "for a moment, with some peace after it");
        scene.wait(2.1f);
        expect(a->canBeStunned(), "which ends");
    }

    void testFairies() {
        Scene scene;
        const auto pollen = scene.caster("fae_pollen", { 1000, 1000 });
        const auto hurt = scene.dummy("human_recruit", { 1080, 1000 }, TeamId::Player);
        const auto machine = scene.dummy("dwarf_rune_golem", { 1000, 1100 }, TeamId::Player);
        scene.change([&] { hurt->setHp(20); });
        scene.sim.tick();
        const auto flying = scene.dummy("fae_lantern", { 1000, 1080 }, TeamId::Player);
        const auto outside = scene.dummy("human_recruit", { 1400, 1000 }, TeamId::Player);
        scene.change([&] { flying->setHp(20); outside->setHp(20); });
        scene.castNow(pollen, { 1100, 1000 });
        scene.sim.tick();
        // It lies on the ground (ADR-0033): whoever stands in it heals, fairies too, and nobody takes it along.
        expect(scene.sim.world().zones().size() == 1, "the blessing lies on the ground");
        scene.wait(4.1f);
        expect(near(hurt->getHp(), 40.0f) && near(flying->getHp(), 40.0f) && machine->getHp() == machine->getMaxHp() &&
               outside->getHp() == 20.0f, "it heals the living in it, five HP a second: " + std::to_string(hurt->getHp()));
        scene.change([&] { hurt->setPosition({ 1500, 1000 }); });
        scene.wait(3.0f);
        expect(near(hurt->getHp(), 40.0f), "and not those who have left it");
        scene.wait(2.0f);
        expect(scene.sim.world().zones().empty(), "after eight seconds it is gone");
        const auto wave = scene.caster("fae_water", { 1000, 1400 });
        const auto foe = scene.dummy("human_recruit", { 1130, 1400 });
        const auto golem = scene.dummy("dwarf_rune_golem", { 900, 1400 });
        scene.sim.tick();
        expect(scene.refusal(wave, golem->getPosition()) == RefusalReason::NoTargetForAbility, "stone does not freeze");
        scene.castNow(wave, foe->getPosition());
        expect(foe->isStunned(), "the wave freezes one enemy");
        scene.wait(2.8f);
        expect(foe->isStunned(), "for three seconds");
        scene.wait(0.4f);
        expect(!foe->isStunned(), "and not longer");
        expect(scene.refusal(wave, foe->getPosition()) != RefusalReason::None, "nor twice in a row");

        const auto lantern = scene.caster("fae_lantern", { 1600, 1000 });
        const auto inside = scene.dummy("human_recruit", { 1700, 1000 }, TeamId::Player);
        const auto beside = scene.dummy("human_recruit", { 1700, 1200 }, TeamId::Player);
        scene.sim.tick();
        scene.castNow(lantern, { 1700, 1000 });
        scene.sim.tick();
        scene.change([&] {
            const float shot = hit(beside, 40, { .aimed = true, .shot = true });
            expect(near(hit(inside, 40, { .aimed = true, .shot = true }), shot * 0.65f), "mist keeps off a third of a shot");
            expect(near(hit(inside, 10, { .aimed = true }), hit(beside, 10, { .aimed = true })), "and nothing of a blow");
        });
    }

    void testDwarves() {
        Scene scene;
        const auto fitter = scene.caster("dwarf_fitter", { 1000, 1000 });
        TypeId machineKind;
        for (const auto id : registry().unitTypeIds()) {
            const auto& data = registry().unitOrDefault(id);
            if ((data.tags & static_cast<unsigned char>(rts::core::data::UnitTag::Machine)) && id.str().starts_with("dwarf_") &&
                data.countsAsArmy && !machineKind.valid()) machineKind = id;
        }
        const auto machine = scene.unit(std::string(machineKind.str()).c_str(), { 1100, 1000 });
        const auto soldier = scene.unit("human_recruit", { 1000, 1100 });
        scene.sim.tick();
        expect(scene.refusal(fitter, soldier->getPosition()) == RefusalReason::NoTargetForAbility, "only a machine can be overloaded");
        scene.castNow(fitter, machine->getPosition());
        expect(machine->hasEffect(skill("overload")) && !machine->isDisarmed() && machine->isLockedByEffect(), "it runs hot at first");
        scene.change([&] { fitter->setMp(200); });
        scene.wait(5.9f);
        expect(!machine->isDisarmed(), "for six seconds");
        scene.wait(0.2f);
        expect(machine->isDisarmed(), "and then cannot strike");
        scene.change([&] { machine->cleanse(); });
        expect(machine->isDisarmed(), "whatever anybody pours over it");
        scene.wait(3.0f);
        expect(!machine->hasEffect(skill("overload")), "for three more");

        const auto surveyor = scene.caster("dwarf_surveyor", { 1000, 1400 });
        const auto foe = scene.dummy("human_shield", { 1200, 1400 });
        const auto twin = scene.dummy("human_shield", { 1200, 1900 });
        scene.sim.tick();
        scene.castNow(surveyor, foe->getPosition());
        scene.change([&] {
            expect(near(hit(foe, 40), hit(twin, 40) * 1.25f), "a weak spot costs a quarter more");
            expect(near(hit(foe, 40, {}), hit(twin, 40, {})), "but not in a blast");
        });

        const auto golem = scene.caster("dwarf_rune_golem", { 1000, 1700 });
        std::vector<UnitPtr> friends;
        for (int i = 0; i < 7; ++i) {
            friends.push_back(scene.dummy("human_recruit", { 1000.0f + 25.0f * static_cast<float>(i % 4 + 1), 1700.0f + 40.0f * static_cast<float>(i / 4) }, TeamId::Player));
        }
        scene.sim.tick();
        scene.castNow(golem, {});
        expect(near(golem->shield(), 50.0f) && std::ranges::count_if(friends, [](const auto& one) { return one->shield() > 0; }) == 5,
               "the barrier covers the golem and the five next to it");
        const auto first = friends.front();
        scene.change([&] {
            const float hp = first->getHp();
            first->sufferDamage(20.0f + first->getArmor(), nullptr, {});
            expect(near(first->getHp(), hp) && near(first->shield(), 30.0f), "it takes the damage first");
            first->sufferDamage(45.0f + first->getArmor(), nullptr, {});
            expect(near(first->getHp(), hp - 15.0f) && first->shield() == 0.0f && !first->hasEffect(skill("rune_barrier")),
                   "what is too much for it goes on to the HP");
            first->receive(*registry().ability(skill("rune_barrier")));
            first->receive(*registry().ability(skill("rune_barrier")));
            expect(near(first->shield(), 50.0f), "and two of them are no more than one");
        });
    }

    void testUndead() {
        Scene scene;
        const auto duelist = scene.caster("undead_duelist", { 1000, 1000 });
        const auto foe = scene.dummy("human_recruit", { 1080, 1000 });
        const auto stone = scene.dummy("dwarf_rune_golem", { 930, 1000 });
        scene.change([&] { duelist->setHp(20); foe->setHp(30); });
        scene.sim.tick();
        expect(scene.refusal(duelist, stone->getPosition()) == RefusalReason::NoTargetForAbility, "there is no blood in stone");
        scene.change([&] { duelist->stop(); });
        scene.castNow(duelist, foe->getPosition());
        expect(foe->getAction() == rts::core::model::ActionType::Dead, "it drains the last of it");
        expect(duelist->getHp() == 20.0f, "and gives the duelist nothing, for the undead never heal (ADR-0033): " + std::to_string(duelist->getHp()));

        const auto count = scene.caster("undead_nightcount", { 1500, 1000 });
        const auto fighter = scene.unit("undead_bones", { 1600, 1000 });
        scene.sim.tick();
        scene.castNow(count, {});
        expect(count->hasEffect(skill("blood_pact")), "the pact holds for the count");
        (void)fighter;
    }

    void testDemons() {
        Scene scene;
        const auto chain = scene.caster("demon_chain", { 1000, 1000 });
        const auto foe = scene.unit("human_mage", { 1120, 1000 }, TeamId::Enemy);
        scene.sim.tick();
        scene.castNow(chain, foe->getPosition());
        const auto at = foe->getPosition();
        scene.change([&] { foe->moveTo({ 1500, 1000 }); });
        scene.wait(2.0f);
        expect(foe->isRooted() && near(foe->getPosition().x, at.x), "who is bound stays there");
        expect(!foe->isStunned() && foe->canAct(), "but can do everything else");
        scene.wait(2.5f);
        expect(foe->getPosition().x > at.x + 10, "and goes on afterwards");

        const auto binder = scene.caster("demon_binder", { 1000, 1400 });
        const auto a = scene.dummy("human_recruit", { 1150, 1400 });
        const auto b = scene.dummy("human_recruit", { 1220, 1400 });
        const float armor = a->getArmor();
        scene.sim.tick();
        scene.castNow(binder, a->getPosition());
        expect(near(a->getArmor(), armor - 2) && near(b->getArmor(), armor - 2), "the brand spreads to those beside");

        const auto sun = scene.caster("demon_eclipse", { 1000, 1800 });
        const auto c = scene.dummy("human_shield", { 1250, 1800 });
        const auto bird = scene.dummy("human_skyguard", { 1150, 1880 });
        const float hp = c->getHp(), birdHp = bird->getHp();
        scene.sim.tick();
        scene.castNow(sun, { 1150, 1800 });
        expect(near(c->getHp(), hp) && std::as_const(scene.sim.world()).zones().size() == 1, "there is a warning first");
        scene.change([&] { sun->sufferDamage(99999, nullptr, {}); });
        scene.sim.tick(29);
        expect(near(c->getPosition().x, 1250.0f), "of a whole second");
        scene.sim.tick(2);
        expect(c->getHp() < hp && near(c->getPosition().x, 1175.0f), "and it comes, whoever is dead by then: " + std::to_string(c->getPosition().x));
        expect(near(bird->getHp(), birdHp) && std::as_const(scene.sim.world()).zones().empty(), "over the ground only, and once");

        // A wall is in the way.
        Scene walled;
        const auto other = walled.caster("demon_eclipse", { 1000, 1000 });
        walled.change([&] { walled.sim.world().addElement(std::make_shared<Building>(buildingId("human_drill_yard"), Vector2D { 1200, 1000 }, TeamId::Enemy)); });
        const auto behind = walled.dummy("human_shield", { 1290, 1000 });
        walled.sim.tick();
        const float x = behind->getPosition().x;
        walled.change([&] { other->beginCast({ 1180, 1000 }, {}, false); });
        walled.sim.tick(45);
        expect(behind->getHp() < behind->getMaxHp() && behind->getPosition().x > 1200.0f && behind->getPosition().x <= x,
               "it drags nobody through a building");
    }

    // The three of a race share the command card, so each has a key of its own. And every word is there.
    void testButtons() {
        std::map<std::string, std::string> keys;
        for (const auto id : registry().unitTypeIds()) {
            const auto* ability = registry().ability(registry().unitOrDefault(id).ability);
            if (!ability) continue;
            const std::string race(id.str().substr(0, id.str().find('_')));
            expect(ability->hotkey.size() == 1 && !keys[race].contains(ability->hotkey) &&
                   std::string("MASHPGBRTC").find(ability->hotkey) == std::string::npos, race + " has two buttons with one key");
            keys[race] += ability->hotkey;
            const auto tooltip = rts::core::manager::abilityTooltip(*ability, 0, false, { .reason = RefusalReason::NotEnoughMp, .missingMp = 7 });
            std::string words = tooltip.title;
            for (const auto& item : tooltip.costs) words += item.text;
            for (const auto& item : tooltip.lines) words += item.text;
            expect(words.find('{') == std::string::npos && words.find("ability.") == std::string::npos &&
                   words.find("refusal.") == std::string::npos && tooltip.costs.front().missing, "the words of " + tooltip.title);
        }
        expect(keys.size() == 6 && std::ranges::all_of(keys, [](const auto& one) {
            return one.second.size() == (one.first == "human" ? 4 : 3);  // and the medic of the humans
        }), "six races with three abilities each");
    }

    // Every attack time and change of speed in hundredths gives the tick that whole numbers give.
    void testAttackTicks() {
        bool exact = true;
        for (int hundredths = 20; hundredths <= 400; ++hundredths) {
            for (int share = -50; share <= 60; ++share) {
                const int most = 100 + share;
                const int ticks = (hundredths * rts::core::sim::kLogicTickHz + most - 1) / most;
                exact = exact && ticks == rts::core::model::ticksAtSpeed(
                    rts::core::sim::Fixed::fromFloat(static_cast<float>(hundredths) / 100.0f),
                    rts::core::sim::Fixed::fromFloat(static_cast<float>(share) / 100.0f));
            }
        }
        expect(exact, "the ticks between two blows at another speed");
    }

    void testLimits() {
        Scene scene;
        const auto one = scene.dummy("human_shield", { 1000, 1000 }, TeamId::Player);
        scene.change([&] {
            const auto& cry = *registry().ability(skill("battle_cry"));
            one->receive(cry);
            const int ticks = one->effects().front().ticks;
            one->receive(cry);
            expect(one->effects().size() == 1 && one->effects().front().ticks == ticks, "the same ability does not add up");
            one->receive(*registry().ability(skill("weak_spot")));
            const float more = hit(one, 1);
            expect(more <= 1.25f + 0.01f, "a quarter more of the least damage");
        });
        // What a fusion or a change does with it.
        Scene water;
        const auto wave = water.caster("fae_water", { 1000, 1000 });
        water.change([&] {
            wave->setMp(70);
            wave->receive(*registry().ability(skill("dirge_of_death")));
            wave->receive(*registry().ability(skill("rune_barrier")));
        });
        TypeId fused, partner;
        for (const auto kind : registry().fusions()) {
            const auto& from = registry().unitOrDefault(kind).fusedFrom;
            if (from[0] == wave->typeId() && from[1] != wave->typeId()) { fused = kind; partner = from[1]; }
            else if (from[1] == wave->typeId() && from[0] != wave->typeId()) { fused = kind; partner = from[0]; }
        }
        expect(fused.valid(), "the wave can become something with another spirit");
        const auto other = water.unit(std::string(partner.str()).c_str(), { 1040, 1000 });
        UnitPtr second;
        water.change([&] {
            wave->fuseWith(*other, registry().unitOrDefault(fused), 0);
            expect(wave->mp() == (wave->ability() ? wave->mp() : 70) && wave->hasEffect(skill("dirge_of_death")), "a fusion does not wash off a curse");
            second = wave->split(wave->getHp() * 0.5f, 0);
        });
        const auto part = wave->typeId() == unitId("fae_water") ? wave : second;
        const auto rest = part == wave ? second : wave;
        expect(part && part->mp() == 70, "and the wave has the MP again that it had");
        expect(part && rest && (part->shield() > 0) != (rest->shield() > 0), "the shield is there only once");
        expect(part && rest && part->hasEffect(skill("dirge_of_death")) && rest->hasEffect(skill("dirge_of_death")), "the curse is on both");
    }

    void testThoseWhoCastThemselves() {
        // The player's do nothing until they are allowed to, and then wait for three.
        Scene scene;
        const auto golem = scene.caster("dwarf_rune_golem", { 1000, 1000 });
        std::vector<UnitPtr> friends;
        for (int i = 0; i < 3; ++i) friends.push_back(scene.unit("human_shield", { 1040.0f, 930.0f + 60.0f * static_cast<float>(i) }));
        const auto foes = std::vector { scene.unit("human_shield", { 1110, 960 }, TeamId::Enemy), scene.unit("human_shield", { 1110, 1020 }, TeamId::Enemy) };
        scene.sim.tick(60);
        expect(golem->cast().restTicks == 0 && golem->mp() == 250, "nobody uses an ability unasked");
        scene.sim.select(golem->entityId());
        scene.sim.send(command::LeaveAbilityCommand(golem->abilityId(), true));
        expect(golem->cast().runsItself, "but it can be left to them");
        scene.sim.tickUntil([&] { return golem->cast().restTicks > 0; }, 200);
        expect(golem->cast().restTicks > 0 && friends.front()->shield() > 0, "then the golem helps those who fight");
        scene.sim.send(command::LeaveAbilityCommand(golem->abilityId(), false));
        expect(!golem->cast().runsItself, "until it is taken back");
        const auto knight = scene.caster("human_knight", { 1000, 1300 });
        scene.sim.select(knight->entityId());
        scene.sim.send(command::LeaveAbilityCommand(knight->abilityId(), true));
        expect(!knight->cast().runsItself, "a battle cry is for the player to give");

        // An AI uses them by the same rules.
        Scene ai(false);
        const auto mage = ai.caster("human_mage", { 1000, 1000 }, TeamId::Enemy);
        const auto cantor = ai.caster("undead_cantor", { 1150, 1000 });
        ai.change([&] { mage->holdPosition(); cantor->holdPosition(); });
        ai.sim.tickUntil([&] { return cantor->isSilenced(); }, 60);
        expect(cantor->isSilenced() && mage->mp() < 200, "the AI silences somebody who could cast");
        Scene none(false);
        const auto lonely = none.caster("human_mage", { 1000, 1000 }, TeamId::Enemy);
        const auto plain = none.dummy("human_recruit", { 1150, 1000 }, TeamId::Player);
        none.change([&] { lonely->holdPosition(); });
        none.sim.tick(60);
        expect(!plain->isSilenced() && lonely->mp() == 200, "and spares its MP before somebody who cannot");
    }

    void testSavesGoOnTheSame() {
        const auto play = [](const int savedAt) {
            Scene scene(false);
            const char* own[] { "human_knight", "human_mage", "human_alchemist", "dwarf_rune_golem", "fae_pollen", "demon_eclipse",
                                "monster_spider", "dwarf_surveyor", "human_shield" };
            const char* foes[] { "undead_cantor", "undead_nightcount", "undead_duelist", "demon_chain", "demon_binder", "monster_troll",
                                 "fae_lantern", "fae_water", "monster_herder" };
            std::vector<UnitPtr> casters;
            for (int i = 0; i < 9; ++i) {
                const float y = 900.0f + 45.0f * static_cast<float>(i);
                const auto mine = scene.unit(own[i], { 1000, y });
                const auto theirs = scene.unit(foes[i], { 1190, y }, TeamId::Enemy);
                scene.change([&] {
                    if (mine->ability()) mine->setMp(mine->ability()->mpMost);
                    if (theirs->ability()) theirs->setMp(theirs->ability()->mpMost);
                });
            }
            const auto mineOf = [&](const char* id) { return scene.sim.units(TeamId::Player, unitId(id)); };
            const auto order = [&](const char* id, const Vector2D& at) {
                const auto ones = mineOf(id);
                if (ones.empty()) return;
                scene.sim.select(ones.front()->entityId());
                scene.sim.send(command::UseAbilityCommand(ones.front()->abilityId(), at));
            };
            for (int tick = 0; tick < 420; ++tick) {
                if (tick == 5) {
                    order("dwarf_rune_golem", {});
                    scene.sim.send(command::LeaveAbilityCommand(skill("rune_barrier"), true));
                }
                if (tick == 10) { order("demon_eclipse", { 1150, 1080 }); order("human_mage", { 1190, 1000 }); }
                if (tick == 30) { order("monster_spider", { 1150, 1100 }); order("human_knight", {}); }
                if (tick == 60) order("human_alchemist", { 1050, 1000 });
                if (tick == savedAt) {
                    const auto before = scene.sim.worldHash();
                    scene.sim.send(command::SaveGameCommand());
                    scene.sim.send(command::LoadGameCommand());
                    expect(scene.sim.worldHash() == before, "loaded at tick " + std::to_string(savedAt) + ", the match is the saved one");
                }
                scene.sim.tick();
            }
            return scene.sim.worldHash();
        };
        const auto straight = play(-1);
        expect(play(-1) == straight, "the same match again is the same");
        for (const int at : { 7, 12, 16, 25, 35, 42, 50, 64, 80, 130, 200, 300 }) {
            expect(play(at) == straight, "saved at tick " + std::to_string(at) + ", the match goes on the same");
        }
    }
}

int main() {
    g_dir = std::filesystem::temp_directory_path() / "rts_skills";
    std::error_code ec;
    std::filesystem::create_directories(g_dir, ec);
    if (!registry().loadFromDirectory(rts::core::data::DataRoot)) {
        std::cerr << "[rts_skills] FAIL: DataRegistry could not load data/\n";
        return 1;
    }

    testMp();
    testCastingCosts();
    testWhatCallsItOff();
    testTargets();
    testOneOfManyCasts();
    testHumans();
    testMonsters();
    testFairies();
    testDwarves();
    testUndead();
    testDemons();
    testButtons();
    testAttackTicks();
    testLimits();
    testThoseWhoCastThemselves();
    testSavesGoOnTheSame();

    std::filesystem::remove_all(g_dir, ec);
    if (g_failures > 0) {
        std::cerr << "[rts_skills] " << g_failures << " check(s) failed\n";
        return 1;
    }
    std::cout << "[rts_skills] all checks passed\n";
    return 0;
}

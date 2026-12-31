#include "core/data/DataRegistry.hpp"

#include <algorithm>
#include <fstream>
#include <iostream>
#include <filesystem>
#include <optional>
#include <vector>
#include <string>

#include <nlohmann/json.hpp>

namespace rts::core::data {
    namespace model = ::rts::core::model;
    using json = nlohmann::json;

    namespace {
        WeaponType weaponTypeFromString(const std::string& s, const WeaponType fallback) {
            if (s == "normal") return WeaponType::Normal;
            if (s == "pierce") return WeaponType::Pierce;
            if (s == "siege")  return WeaponType::Siege;
            if (s == "magic")  return WeaponType::Magic;
            return fallback;
        }

        ArmorType armorTypeFromString(const std::string& s, const ArmorType fallback) {
            if (s == "unarmored") return ArmorType::Unarmored;
            if (s == "light")     return ArmorType::Light;
            if (s == "heavy")     return ArmorType::Heavy;
            if (s == "fortified") return ArmorType::Fortified;
            return fallback;
        }

        MovementDomain movementDomainFromString(const std::string& s, const MovementDomain fallback) {
            if (s == "ground") return MovementDomain::Ground;
            if (s == "air")    return MovementDomain::Air;
            return fallback;
        }

        std::optional<UnitTag> tagFromString(const std::string& s) {
            if (s == "living")   return UnitTag::Living;
            if (s == "machine")  return UnitTag::Machine;
            if (s == "undead")   return UnitTag::Undead;
            if (s == "spirit")   return UnitTag::Spirit;
            if (s == "summoned") return UnitTag::Summoned;
            if (s == "fairy")    return UnitTag::Fairy;
            if (s == "construct") return UnitTag::Construct;
            return std::nullopt;
        }

        // False when one of the names is unknown.
        bool readTags(const json& names, unsigned char& tags) {
            tags = 0;
            bool known = true;
            for (const auto& name : names) {
                const auto tag = tagFromString(name.get<std::string>());
                known = known && tag;
                tags |= tag ? static_cast<unsigned char>(*tag) : 0;
            }
            return known;
        }

        EffectData effectFrom(const json& e) {
            return { .attackSpeed = e.value("attackSpeed", 0.0f), .moveSpeed = e.value("moveSpeed", 0.0f),
                     .armor = e.value("armor", 0.0f), .damageTaken = e.value("damageTaken", 0.0f),
                     .rangedTaken = e.value("rangedTaken", 0.0f), .healPerSecond = e.value("healPerSecond", 0.0f),
                     .shield = e.value("shield", 0.0f),
                     .silences = e.value("silences", false), .roots = e.value("roots", false),
                     .disarms = e.value("disarms", false) };
        }

        // Empty when something about it is wrong; the reason is on std::cerr then.
        std::optional<AbilityData> abilityFrom(const std::string& id, const json& e, const json& grades) {
            AbilityData a;
            a.typeId = type::TypeId::intern(id);
            const auto wrong = [&](const std::string& what) {
                std::cerr << "[DataRegistry] ability '" << id << "' " << what << ", skipped\n";
                return std::nullopt;
            };
            const auto grade = grades.value(e.value("grade", std::string {}), json {});
            if (!grade.is_object()) return wrong("has an unknown grade");
            a.mpMost = grade.value("most", 0);
            a.mpAtStart = grade.value("atStart", 0);
            a.mpPartsPerTick = grade.value("partsPerTick", 0);
            a.mpCost = e.value("mpCost", 0);
            a.reuseSeconds = e.value("reuseSeconds", 0.0f);
            a.windupSeconds = e.value("windupSeconds", a.windupSeconds);
            const auto target = e.value("target", std::string {});
            const auto side = e.value("side", std::string {});
            if (target == "self") a.target = AbilityTarget::Self;
            else if (target == "point") a.target = AbilityTarget::Point;
            else if (target == "unit") a.target = AbilityTarget::Unit;
            else return wrong("has an unknown target");
            if (side == "self") a.side = AbilitySide::Self;
            else if (side == "friends") a.side = AbilitySide::Friends;
            else if (side == "enemies") a.side = AbilitySide::Enemies;
            else return wrong("has an unknown side");
            a.reach = e.value("reach", 0.0f);
            a.radius = e.value("radius", 0.0f);
            a.most = e.value("most", 0);
            if (!readTags(e.value("only", json::array()), a.onlyTags) ||
                !readTags(e.value("except", json::array()), a.exceptTags)) return wrong("names an unknown tag");
            a.onlyGround = e.value("onlyGround", false);
            a.seconds = e.value("seconds", 0.0f);
            a.effect = effectFrom(e.value("effect", json::object()));
            a.isZone = e.value("isZone", false);
            a.omenSeconds = e.value("omenSeconds", 0.0f);
            if (e.contains("after")) {
                a.afterSeconds = e["after"].value("seconds", 0.0f);
                a.after = effectFrom(e["after"]);
            }
            a.stunSeconds = e.value("stunSeconds", 0.0f);
            a.cleanses = e.value("cleanses", false);
            a.damage = e.value("damage", 0.0f);
            a.heal = e.value("heal", 0.0f);
            a.pull = e.value("pull", 0.0f);
            a.restAfterArrival = e.value("restAfterArrival", 0.0f);
            a.canRunItself = e.value("canRunItself", false);
            a.worthFrom = e.value("worthFrom", 1);
            a.hotkey = e.value("hotkey", std::string {});
            a.color = static_cast<std::uint32_t>(std::stoul(e.value("color", std::string { "FFFFFFFF" }), nullptr, 16));

            if (a.mpPartsPerTick <= 0 || a.mpCost <= 0 || a.mpCost > a.mpMost || a.mpAtStart > a.mpMost)
                return wrong("costs nothing, or more MP than there can be");
            if (a.reuseSeconds <= 0.0f || a.windupSeconds <= 0.0f) return wrong("needs reuseSeconds and windupSeconds");
            if (a.target != AbilityTarget::Self && a.reach <= 0.0f) return wrong("needs a reach");
            if (a.target == AbilityTarget::Point && a.radius <= 0.0f) return wrong("needs a radius");
            if (a.isZone && (a.radius <= 0.0f || !a.lasts() || a.target == AbilityTarget::Unit))
                return wrong("is a zone without a place, a radius or a time");
            if (!a.lasts() && a.stunSeconds <= 0.0f && !a.cleanses && a.heal <= 0.0f && a.damage <= 0.0f && a.pull <= 0.0f)
                return wrong("does nothing");
            return a;
        }

        // Nothing when a number in it makes no sense.
        std::optional<GatheringData> gatheringFrom(const json& e) {
            GatheringData d;
            if (const auto t = e.find("transmit"); t != e.end()) {
                d.transmitSeconds = t->value("everySeconds", 0.0f);
                d.takes = t->value("takes", 0);
                d.gives = t->value("gives", 0);
                if (d.transmitSeconds <= 0.0f || d.gives <= 0 || d.takes < d.gives) return std::nullopt;
            }
            if (const auto c = e.find("crewPercent"); c != e.end()) {
                if (c->size() != d.crewPercent.size()) return std::nullopt;
                for (std::size_t i = 0; i < d.crewPercent.size(); ++i) d.crewPercent[i] = (*c)[i].get<int>();
            }
            if (const auto w = e.find("warmUp"); w != e.end()) {
                d.warmUpSeconds = w->value("seconds", 0.0f);
                d.warmPercent = w->value("percent", 0);
                if (d.warmUpSeconds <= 0.0f) return std::nullopt;
            }
            if (d.warmPercent <= 0 || std::ranges::any_of(d.crewPercent, [](const int percent) { return percent <= 0; })) {
                return std::nullopt;
            }
            if (const auto l = e.find("laborer"); l != e.end()) {
                d.laborer = type::TypeId::intern(l->value("unit", std::string {}));
                d.laborerRemains = l->value("remains", 0);
                d.mostLaborers = l->value("most", 0);
                if (d.laborerRemains <= 0 || d.mostLaborers <= 0) return std::nullopt;
            }
            return d;
        }

        // Empty when it is not exactly one way to repair; the reason is on std::cerr then.
        std::optional<BuildingRepairData> buildingRepairFrom(const std::string& race, const json& e) {
            // These are counted in whole HP, coins and heads. A fraction would be cut down, half an HP for a coin to
            // none, and the coin would then never be used up.
            static const std::vector<std::string> kWhole { "hpPerSecond", "hpPerGold", "maxHelpers", "cost" };
            struct Way { const char* name; BuildingRepairKind kind; std::vector<std::string> fields; };
            static const std::vector<Way> kWays {
                { "workers", BuildingRepairKind::Workers, { "hpPerSecond", "hpPerGold", "maxHelpers" } },
                { "regrow", BuildingRepairKind::Regrow, { "percentPerSecond" } },
                { "calm", BuildingRepairKind::Calm, { "percentPerSecond", "calmSeconds" } },
                { "remains", BuildingRepairKind::Remains, { "cost", "percent", "reuseSeconds" } },
                { "mana", BuildingRepairKind::Mana, { "cost", "percent", "reuseSeconds" } },
            };
            const auto wrong = [&](const std::string& what) {
                std::cerr << "[DataRegistry] race '" << race << "': buildingRepair " << what << ", ignored\n";
                return std::nullopt;
            };
            if (!e.is_object() || !e.contains("kind") || !e["kind"].is_string()) return wrong("needs one kind");
            const auto way = std::ranges::find(kWays, e["kind"].get<std::string>(), &Way::name);
            if (way == kWays.end()) return wrong("has an unknown kind");
            for (const auto& [field, value] : e.items()) {
                if (field == "kind") continue;
                // A field of another way would be a second way to repair.
                if (!std::ranges::contains(way->fields, field)) return wrong("'" + std::string(way->name) + "' has no '" + field + "'");
                if (!value.is_number() || value.get<double>() <= 0.0) return wrong("needs " + field + " above 0");
                if (std::ranges::contains(kWhole, field) && !value.is_number_integer()) return wrong("needs a whole number for " + field);
            }
            for (const auto& field : way->fields) {
                if (!e.contains(field)) return wrong("'" + std::string(way->name) + "' needs " + field);
            }
            BuildingRepairData d { .kind = way->kind };
            d.hpPerSecond = e.value("hpPerSecond", d.hpPerSecond);
            d.hpPerGold = e.value("hpPerGold", d.hpPerGold);
            d.maxHelpers = e.value("maxHelpers", d.maxHelpers);
            d.percentPerSecond = sim::Fixed::fromFloat(e.value("percentPerSecond", 0.0f));
            d.calmSeconds = e.value("calmSeconds", 0.0f);
            d.cost = e.value("cost", 0);
            d.percent = sim::Fixed::fromFloat(e.value("percent", 0.0f));
            d.reuseSeconds = e.value("reuseSeconds", 0.0f);
            return d;
        }

        RecoveryData recoveryFrom(const json& r) {
            return { r.value("amount", 0.0f), r.value("everySeconds", 1.0f), r.value("afterSeconds", 0.0f),
                     sim::Fixed::fromFloat(r.value("percent", 0.0f)) };
        }

        // Each entry is a building, or a list of buildings of which one is enough.
        std::vector<AnyBuilding> requirementsFrom(const json& list) {
            std::vector<AnyBuilding> groups;
            for (const auto& entry : list) {
                AnyBuilding group;
                for (const auto& id : entry.is_array() ? entry : json::array({ entry })) {
                    group.push_back(type::TypeId::intern(id.get<std::string>()));
                }
                groups.push_back(std::move(group));
            }
            return groups;
        }

        bool readJsonFile(const std::string& path, json& out) {
            std::ifstream in(path);
            if (!in) {
                std::cerr << "[DataRegistry] cannot open " << path
                          << " (keeping built-in defaults)\n";
                return false;
            }
            try {
                in >> out;
            } catch (const std::exception& e) {
                std::cerr << "[DataRegistry] parse error in " << path << ": "
                          << e.what() << " (keeping built-in defaults)\n";
                return false;
            }
            return true;
        }

        // Logs a warning and returns false when a numeric field is non-positive.
        bool requirePositive(const char* field, const std::string& id, double value) {
            if (value <= 0.0) {
                std::cerr << "[DataRegistry] '" << id << "': " << field
                          << " must be > 0 (was " << value << "), entry skipped\n";
                return false;
            }
            return true;
        }

        // One that makes no sense is left out and the old one stays.
        bool readClickBox(const json& entry, const std::string& id, ClickBox& box) {
            const auto it = entry.find("clickBox");
            if (it == entry.end()) return true;
            const ClickBox read { it->value("halfWidth", box.halfWidth), it->value("above", box.above),
                                  it->value("below", box.below) };
            if (!read.valid()) {
                std::cerr << "[DataRegistry] '" << id << "': clickBox needs sizes up to " << ClickBox::kMost << ", ignored\n";
                return false;
            }
            box = read;
            return true;
        }
    }

    DataRegistry::DataRegistry() {
        seedDefaults();
    }

    DataRegistry& DataRegistry::global() {
        static DataRegistry instance;
        return instance;
    }

    void DataRegistry::seedDefaults() {
        m_unitIds = {
            { "lancer", ::rts::UnitType::Marine },
            { "marine", ::rts::UnitType::Marine },
            { "warrior", ::rts::UnitType::Warrior },
            { "archer", ::rts::UnitType::Archer },
            { "worker", ::rts::UnitType::Worker },
        };
        m_resourceIds = {
            { "gold", ResourceType::Gold },
            { "mana", ResourceType::Mana },
        };

        // ── TypeId 다리 (Phase 1.6b) ────────────────────────────────────────
        // 정규 id 는 data/*.json 의 "id" 와 같아야 한다. m_unitIds 에는 별칭도
        // 있지만("lancer" -> Marine) 정규 id 는 하나다 — 별칭까지 인터닝하면
        // 같은 유닛이 서로 다른 TypeId 두 개를 갖게 되고, 그 둘의 stableHash 가
        // 달라 해시가 무엇을 가리키는지 알 수 없게 된다.
        // 내장 유닛은 여기서 TypeId 를 얻고 그 키로 저장된다. enum 은 옛 코드를
        // 위한 별칭으로만 남는다.
        const auto bindUnit = [this](const ::rts::UnitType type, const char* id) {
            const auto tid = type::TypeId::intern(id);
            m_unitTypeIds[type] = tid;
            m_unitByTypeId[tid.index()] = type;
            auto d = defaultUnitStaticDataFor(type);
            d.typeId = tid;
            m_units[tid.index()] = d;
        };
        bindUnit(::rts::UnitType::Marine,  "marine");
        bindUnit(::rts::UnitType::Warrior, "warrior");
        bindUnit(::rts::UnitType::Archer,  "archer");
        bindUnit(::rts::UnitType::Worker,  "worker");

        const auto bindBuilding = [this](const model::BuildingType type, const char* id) {
            const auto tid = type::TypeId::intern(id);
            m_buildingTypeIds[type] = tid;
            auto d = defaultBuildingStaticDataFor(type);
            d.typeId = tid;
            m_buildings[tid.index()] = d;
        };
        bindBuilding(model::BuildingType::TownHall, "town_hall");
        bindBuilding(model::BuildingType::Barracks, "barracks");
        m_races = { RaceStaticData {
            .typeId = type::TypeId::intern("human"),
            .displayName = "Human",
            .buildings = { typeIdFor(model::BuildingType::TownHall), typeIdFor(model::BuildingType::Barracks) }
        } };

        const auto bindResource = [this](const ResourceType type, const char* id) {
            const auto tid = type::TypeId::intern(id);
            m_resourceTypeIds[type] = tid;
            m_resourceByTypeId[tid.index()] = type;
            auto d = defaultResourceStaticDataFor(type);
            d.typeId = tid;
            m_resources[tid.index()] = d;
        };
        bindResource(ResourceType::Gold, "gold");
        bindResource(ResourceType::Mana, "mana");

        seedSprites();
    }

    void DataRegistry::seedSprites() {
        // Built-in clips mirror the previously hard-coded Tiny Swords layout, so
        // rendering still works when data/animations.json is absent.
        auto unitClip = [](std::string texture, int frameCount, float fps) {
            return SpriteClip {
                .texture = std::move(texture), .frameCount = frameCount, .fps = fps,
                .sourceX = 0, .sourceY = 0, .sourceW = 192, .sourceH = 192,
                .displayW = 96.f, .displayH = 96.f, .anchorX = 48.f, .anchorY = 96.f,
                .trim = true
            };
        };
        m_sprites["unit.warrior.blue.idle"]   = unitClip("Units/Blue Units/Warrior/Warrior_Idle.png", 8, 6.f);
        m_sprites["unit.warrior.blue.move"]   = unitClip("Units/Blue Units/Warrior/Warrior_Run.png", 6, 10.f);
        m_sprites["unit.warrior.blue.attack"] = unitClip("Units/Blue Units/Warrior/Warrior_Attack1.png", 4, 8.f);
        m_sprites["unit.warrior.blue.hold"]   = unitClip("Units/Blue Units/Warrior/Warrior_Guard.png", 6, 6.f);
        m_sprites["unit.warrior.red.idle"]    = unitClip("Units/Red Units/Warrior/Warrior_Idle.png", 8, 6.f);
        m_sprites["unit.warrior.red.move"]    = unitClip("Units/Red Units/Warrior/Warrior_Run.png", 6, 10.f);
        m_sprites["unit.warrior.red.attack"]  = unitClip("Units/Red Units/Warrior/Warrior_Attack1.png", 4, 8.f);
        m_sprites["unit.warrior.red.hold"]    = unitClip("Units/Red Units/Warrior/Warrior_Guard.png", 6, 6.f);

        auto sheetClip = [](std::string texture, const int frameCount, const float fps,
                            const int sourceSize, const float displaySize) {
            return SpriteClip {
                .texture = std::move(texture), .frameCount = frameCount, .fps = fps,
                .sourceX = 0, .sourceY = 0, .sourceW = sourceSize, .sourceH = sourceSize,
                .displayW = displaySize, .displayH = displaySize,
                .anchorX = displaySize * 0.5f, .anchorY = displaySize,
                .trim = true
            };
        };
        const auto seedArcher = [&](const std::string& teamKey, const std::string& teamFolder) {
            const std::string prefix = "unit.archer." + teamKey + ".";
            const std::string folder = "Units/" + teamFolder + " Units/Archer/";
            m_sprites[prefix + "idle"] = sheetClip(folder + "Archer_Idle.png", 6, 6.f, 192, 96.f);
            m_sprites[prefix + "move"] = sheetClip(folder + "Archer_Run.png", 4, 10.f, 192, 96.f);
            m_sprites[prefix + "attack"] = sheetClip(folder + "Archer_Shoot.png", 8, 8.f, 192, 96.f);
            m_sprites[prefix + "hold"] = m_sprites[prefix + "idle"];
            m_sprites[prefix + "projectile"] = SpriteClip { .texture = folder + "Arrow.png", .displayW = 42.f, .displayH = 42.f, .trim = true };
        };
        seedArcher("blue", "Blue");
        seedArcher("red", "Red");

        const auto seedLancer = [&](const std::string& teamKey, const std::string& teamFolder) {
            const std::string prefix = "unit.lancer." + teamKey + ".";
            const std::string folder = "Units/" + teamFolder + " Units/Lancer/";
            m_sprites[prefix + "idle"] = sheetClip(folder + "Lancer_Idle.png", 12, 6.f, 320, 112.f);
            m_sprites[prefix + "move"] = sheetClip(folder + "Lancer_Run.png", 6, 10.f, 320, 112.f);
            m_sprites[prefix + "attack"] = sheetClip(folder + "Lancer_Down_Attack.png", 3, 8.f, 320, 112.f);
            m_sprites[prefix + "hold"] = sheetClip(folder + "Lancer_Down_Defence.png", 6, 6.f, 320, 112.f);
        };
        seedLancer("blue", "Blue");
        seedLancer("red", "Red");

        const auto seedPawn = [&](const std::string& teamKey, const std::string& teamFolder) {
            const std::string prefix = "unit.pawn." + teamKey + ".";
            const std::string folder = "Units/" + teamFolder + " Units/Pawn/";
            const auto add = [&](const std::string& key, const std::string& file,
                                 const int frames, const float fps) {
                m_sprites[prefix + key] = unitClip(folder + file, frames, fps);
            };

            add("idle", "Pawn_Idle.png", 8, 6.f);
            add("idle.gold", "Pawn_Idle Gold.png", 8, 6.f);
            add("idle.hammer", "Pawn_Idle Hammer.png", 8, 6.f);
            add("idle.knife", "Pawn_Idle Knife.png", 8, 6.f);
            add("idle.meat", "Pawn_Idle Meat.png", 8, 6.f);
            add("idle.pickaxe", "Pawn_Idle Pickaxe.png", 8, 6.f);
            add("idle.mana", "Pawn_Idle Gold.png", 8, 6.f);
            add("move", "Pawn_Run.png", 6, 10.f);
            add("move.gold", "Pawn_Run Gold.png", 6, 10.f);
            add("move.hammer", "Pawn_Run Hammer.png", 6, 10.f);
            add("move.knife", "Pawn_Run Knife.png", 6, 10.f);
            add("move.meat", "Pawn_Run Meat.png", 6, 10.f);
            add("move.pickaxe", "Pawn_Run Pickaxe.png", 6, 10.f);
            add("move.mana", "Pawn_Run Gold.png", 6, 10.f);
            add("attack", "Pawn_Interact Knife.png", 4, 8.f);
            add("attack.knife", "Pawn_Interact Knife.png", 4, 8.f);
            add("attack.hammer", "Pawn_Interact Hammer.png", 3, 8.f);
            add("build", "Pawn_Interact Hammer.png", 3, 8.f);
            add("gather.pickaxe", "Pawn_Interact Pickaxe.png", 6, 8.f);
        };
        seedPawn("blue", "Blue");
        seedPawn("red", "Red");

        m_unitSpriteSets = {
            { "warrior", "warrior" }, { "archer", "archer" },
            { "lancer", "lancer" }, { "marine", "lancer" }, { "worker", "pawn" },
        };

        auto buildingClip = [](std::string texture) {
            return SpriteClip {
                .texture = std::move(texture), .frameCount = 1, .fps = 0.f,
                .sourceX = 0, .sourceY = 0, .sourceW = 0, .sourceH = 0,
                .displayW = 128.f, .displayH = 128.f, .anchorX = 64.f, .anchorY = 88.f,
                .trim = true
            };
        };
        m_sprites["building.town_hall.blue"] = buildingClip("Buildings/Blue Buildings/Castle.png");
        m_sprites["building.barracks.blue"]  = buildingClip("Buildings/Blue Buildings/Barracks.png");
        m_sprites["building.town_hall.red"]  = buildingClip("Buildings/Red Buildings/Castle.png");
        m_sprites["building.barracks.red"]   = buildingClip("Buildings/Red Buildings/Barracks.png");

        auto fireClip = [](std::string texture) {
            return SpriteClip {
                .texture = std::move(texture), .frameCount = 8, .fps = 10.f,
                .sourceX = 0, .sourceY = 0, .sourceW = 32, .sourceH = 44,
                .displayW = 64.f, .displayH = 88.f, .anchorX = 32.f, .anchorY = 82.f,
                .trim = false
            };
        };
        m_sprites["effect.fire.1"] = fireClip("../../art/effects/fire_1.png");
        m_sprites["effect.fire.2"] = fireClip("../../art/effects/fire_2.png");
        m_sprites["effect.fire.3"] = fireClip("../../art/effects/fire_3.png");

        for (int stage = 1; stage <= 6; ++stage) {
            m_sprites["resource.gold." + std::to_string(stage)] = SpriteClip {
                .texture = "Terrain/Resources/Gold/Gold Stones/Gold Stone "
                    + std::to_string(stage) + "_Highlight.png",
                .frameCount = 6, .fps = 8.f,
                .sourceX = 0, .sourceY = 0, .sourceW = 128, .sourceH = 128,
                .displayW = 64.f, .displayH = 64.f, .anchorX = 32.f, .anchorY = 48.f,
                .trim = false
            };
        }
        m_sprites["resource.mana"] = SpriteClip {
            .texture = "../../art/mana/mana_vein.png",
            .frameCount = 1, .fps = 0.f,
            .sourceX = 0, .sourceY = 0, .sourceW = 0, .sourceH = 0,
            .displayW = 64.f, .displayH = 64.f, .anchorX = 32.f, .anchorY = 48.f,
            .trim = false
        };
        m_sprites["resource.meat"] = SpriteClip {
            .texture = "Terrain/Resources/Meat/Meat Resource/Meat Resource.png",
            .frameCount = 1, .fps = 0.f,
            .sourceX = 0, .sourceY = 0, .sourceW = 0, .sourceH = 0,
            .displayW = 64.f, .displayH = 64.f, .anchorX = 32.f, .anchorY = 48.f,
            .trim = false
        };

        auto commandClip = [](std::string texture, const bool trim = false) {
            return SpriteClip {
                .texture = std::move(texture), .frameCount = 1, .fps = 0.f,
                .sourceX = 0, .sourceY = 0, .sourceW = 0, .sourceH = 0,
                .displayW = 30.f, .displayH = 30.f, .anchorX = 15.f, .anchorY = 15.f,
                .trim = trim
            };
        };
        m_sprites["command.default"] = commandClip("UI Elements/UI Elements/Icons/Icon_12.png");
        m_sprites["command.move"] = commandClip("UI Elements/UI Elements/Icons/Icon_07.png");
        m_sprites["command.stop"] = commandClip("UI Elements/UI Elements/Icons/Icon_09.png");
        m_sprites["command.hold"] = commandClip("UI Elements/UI Elements/Icons/Icon_06.png");
        m_sprites["command.gather"] = commandClip("Terrain/Resources/Tools/Tool_04.png", true);
        m_sprites["command.build"] = commandClip("UI Elements/UI Elements/Icons/Icon_01.png");
        m_sprites["command.repair"] = commandClip("UI Elements/UI Elements/Icons/Icon_10.png");
        m_sprites["command.attack_move"] = commandClip("UI Elements/UI Elements/Icons/Icon_05.png");
        m_sprites["command.patrol"] = commandClip("UI Elements/UI Elements/Icons/Icon_08.png");
        m_sprites["command.cancel"] = commandClip("UI Elements/UI Elements/Icons/Icon_09.png");
        m_sprites["command.train.worker"] = commandClip("UI Elements/UI Elements/Human Avatars/Avatars_01.png");
        m_sprites["command.train.warrior"] = commandClip("UI Elements/UI Elements/Human Avatars/Avatars_02.png");
        m_sprites["command.train.archer"] = commandClip("UI Elements/UI Elements/Human Avatars/Avatars_03.png");
        m_sprites["command.train.lancer"] = commandClip("UI Elements/UI Elements/Human Avatars/Avatars_04.png");
        m_sprites["command.train.marine"] = commandClip("UI Elements/UI Elements/Human Avatars/Avatars_04.png");
        m_sprites["command.build.town_hall"] = commandClip("Buildings/Blue Buildings/Castle.png", true);
        m_sprites["command.build.barracks"] = commandClip("Buildings/Blue Buildings/Barracks.png", true);
    }

    void DataRegistry::linkConversions() {
        for (auto& [index, data] : m_buildings) {
            data.sendsOnTo.clear();
        }
        for (const auto& race : m_races) {
            for (const auto from : race.buildings) {
                auto& trainer = m_buildings[from.index()];
                for (const auto to : race.buildings) {
                    for (const auto kind : m_buildings[to.index()].produces) {
                        const auto base = unitOrDefault(kind).convertsFrom;
                        if (base.valid() && std::ranges::contains(trainer.produces, base) &&
                            !std::ranges::contains(trainer.sendsOnTo, kind)) {
                            trainer.sendsOnTo.push_back(kind);
                        }
                    }
                }
            }
        }
    }

    bool DataRegistry::linkBuildingRepairs() {
        bool ok = true;
        for (auto& [index, data] : m_buildings) data.repair = {};
        for (auto& race : m_races) {
            auto& rule = race.buildingRepair;
            rule.repairer = rule.isByWorkers() ? workerOf(race) : type::TypeId {};
            for (const auto id : race.buildings) {
                const auto* first = raceBuilding(id);
                if (first != &race && first->buildingRepair.kind != rule.kind) {
                    std::cerr << "[DataRegistry] building '" << id.str() << "' belongs to '" << first->typeId.str() << "' and '"
                              << race.typeId.str() << "', which repair in different ways; it keeps the first\n";
                    ok = false;
                }
                if (first == &race) m_buildings[id.index()].repair = rule;
            }
        }
        return ok;
    }

    bool DataRegistry::isWorkerOfRace(const type::TypeId unit) const {
        return std::ranges::any_of(m_races, [&](const RaceStaticData& race) { return workerOf(race) == unit; });
    }

    model::Cost DataRegistry::fullCost(const UnitStaticData& unitData) const {
        auto cost = unitData.cost();
        if (const auto* base = unitData.convertsFrom.valid() ? unit(unitData.convertsFrom) : nullptr) {
            cost.gold += base->goldCost;
            cost.mana += base->manaCost;
        }
        for (const auto part : unitData.fusedFrom) {
            if (const auto* base = part.valid() ? unit(part) : nullptr) {
                cost.gold += base->goldCost;
                cost.mana += base->manaCost;
            }
        }
        return cost;
    }

    const UnitStaticData* DataRegistry::fusionOf(const type::TypeId a, const type::TypeId b) const {
        for (const auto id : m_fusions) {
            const auto* kind = unit(id);
            const auto& from = kind->fusedFrom;
            if ((from[0] == a && from[1] == b) || (from[0] == b && from[1] == a)) return kind;
        }
        return nullptr;
    }

    const AttuneData* DataRegistry::attunementTo(const type::TypeId kind) const {
        for (const auto id : buildingTypeIds()) {
            const auto& attunes = buildingOrDefault(id).attunes;
            if (std::ranges::contains(attunes.kinds, kind)) return &building(id)->attunes;
        }
        return nullptr;
    }

    model::Cost DataRegistry::conversionCost(const UnitStaticData& unitData) const {
        auto cost = unitData.cost();
        if (unitData.convertsFrom.valid()) {
            cost.food = std::max(0, cost.food - unitOrDefault(unitData.convertsFrom).foodCost);
        }
        return cost;
    }

    type::TypeId DataRegistry::mainBuildingOf(const RaceStaticData& race) const {
        const auto main = std::ranges::find_if(race.buildings, [this](const type::TypeId id) {
            return buildingOrDefault(id).isMainBuilding;
        });
        return main == race.buildings.end() ? type::TypeId {} : *main;
    }

    type::TypeId DataRegistry::workerOf(const RaceStaticData& race) const {
        for (const auto id : race.buildings) {
            for (const auto kind : buildingOrDefault(id).produces) {
                if (unitOrDefault(kind).canGather) return kind;
            }
        }
        return {};
    }

    bool DataRegistry::loadFromDirectory(const std::string& dir) {
        const std::string base = dir.empty() || dir.back() == '/' || dir.back() == '\\'
            ? dir
            : dir + "/";

        bool allOk = true;
        int unitCount = 0, buildingCount = 0, resourceCount = 0;

        // ----- Units -----
        if (json doc; readJsonFile(base + "units.json", doc)) {
            if (doc.contains("huntRule")) {
                const auto& rule = doc["huntRule"];
                m_huntRule = { rule.value("markSeconds", 0.0f), rule.value("bonus", 0.0f), rule.value("immuneSeconds", 0.0f) };
            }
            // Before the units, which name the one they have.
            for (const auto& e : doc.value("abilities", json::array())) {
                const auto id = e.value("id", std::string {});
                const auto ability = abilityFrom(id, e, doc.value("mpGrades", json::object()));
                if (ability && !id.empty()) m_abilities[ability->typeId.index()] = *ability;
                else allOk = false;
            }
            if (doc.contains("fusionRule")) {
                const auto& rule = doc["fusionRule"];
                m_fusionRule = { rule.value("reach", 0.0f), rule.value("splitSeconds", 0.0f), rule.value("restSeconds", 0.0f) };
            }
            if (doc.contains("repairRule")) {
                const auto& rule = doc["repairRule"];
                m_repairRule = { rule.value("hpPerGold", 1), rule.value("hpPerMana", 1), rule.value("maxHelpers", 1) };
                if (!requirePositive("hpPerGold", "repairRule", m_repairRule.hpPerGold) ||
                    !requirePositive("hpPerMana", "repairRule", m_repairRule.hpPerMana)) {
                    m_repairRule = {};
                    allOk = false;
                }
            }
            if (doc.contains("remainsRule")) {
                const auto& rule = doc["remainsRule"];
                m_remainsRule = { rule.value("seconds", 0.0f), rule.value("mostStored", 0) };
            }
            for (const auto& e : doc.value("units", json::array())) {
                const auto id = e.value("id", std::string{});
                if (id.empty()) {
                    std::cerr << "[DataRegistry] unit entry without an id, skipped\n";
                    allOk = false;
                    continue;
                }
                const auto tid = type::TypeId::intern(id);

                // 이미 있으면 그 위에 덮어쓰고(부분 항목도 유효하게), 없으면
                // 새 유닛으로 등록한다. **enum 이 없어도 등록된다** — 여기가
                // "units.json 에 추가하면 등장한다"가 성립하는 지점이다.
                UnitStaticData d;
                if (const auto it = m_units.find(tid.index()); it != m_units.end()) {
                    d = it->second;
                } else {
                    // 안 적은 필드는 UnitStaticData 의 기본값이다(docs/06-DATA-SCHEMA.md 3장).
                    // 워리어에서 가져오면 방어력과 초상화가 말없이 따라온다.
                    d.displayName = id;
                    std::cout << "[DataRegistry] new unit id '" << id << "' registered\n";
                }
                d.typeId = tid;
                d.displayName   = e.value("displayName", d.displayName);
                d.portrait      = e.value("portrait", d.portrait);
                d.maxHp         = e.value("maxHp", d.maxHp);
                d.attackDamage  = e.value("attackDamage", d.attackDamage);
                d.attackRange   = e.value("attackRange", d.attackRange);
                d.attackCooldown= e.value("attackCooldown", d.attackCooldown);
                d.moveSpeed     = e.value("moveSpeed", d.moveSpeed);
                d.armor         = e.value("armor", d.armor);
                d.sightRange    = e.value("sightRange", d.sightRange);
                d.acquisitionRange = e.value("acquisitionRange", d.acquisitionRange);
                d.collisionRadius = e.value("collisionRadius", d.collisionRadius);
                d.buildTimeSeconds= e.value("buildTimeSeconds", d.buildTimeSeconds);
                d.weaponType    = weaponTypeFromString(e.value("weaponType", std::string{}), d.weaponType);
                if (e.contains("attackLine")) d.attackLine = attackLineFromString(e.value("attackLine", std::string{}));
                d.armorType     = armorTypeFromString(e.value("armorType", std::string{}), d.armorType);
                d.domain        = movementDomainFromString(e.value("domain", std::string{}), d.domain);
                d.attacksGround = e.value("attacksGround", d.attacksGround);
                d.attacksAir    = e.value("attacksAir", d.attacksAir);
                if (e.contains("splash")) {
                    const auto& zones = e["splash"];
                    d.splash = { zones.value("inner", 0.0f), zones.value("mid", 0.0f), zones.value("outer", 0.0f),
                                 zones.value("share", 0.0f), zones.value("maxOthers", 0),
                                 zones.value("buildingShare", 1.0f), zones.value("width", 0.0f),
                                 zones.value("fuseSeconds", 0.0f) };
                    // The falloff looks at the zones from the inside out.
                    if (d.splash.inner < 0.0f || d.splash.inner > d.splash.mid || d.splash.mid > d.splash.outer) {
                        std::cerr << "[DataRegistry] unit '" << id << "' splash must be 0 <= inner <= mid <= outer, "
                                                                      "entry skipped\n";
                        allOk = false;
                        continue;
                    }
                }
                if (e.contains("heal")) {
                    d.healAmount = e["heal"].value("amount", 0.0f);
                    if (!requirePositive("heal.amount", id, d.healAmount)) { allOk = false; continue; }
                }
                if (e.contains("repair")) {
                    d.repair = { e["repair"].value("amount", 0.0f), e["repair"].value("flyers", false) };
                    if (!requirePositive("repair.amount", id, d.repair.amount)) { allOk = false; continue; }
                }
                if (e.contains("aura")) {
                    d.aura = { e["aura"].value("radius", 0.0f), e["aura"].value("attack", 0.0f),
                               e["aura"].value("pierceCut", 0.0f), e["aura"].value("stillSeconds", 0.0f) };
                    if (!requirePositive("aura.radius", id, d.aura.radius)) { allOk = false; continue; }
                    if (!requirePositive("aura.attack or aura.pierceCut", id, d.aura.attackBonus + d.aura.pierceCut)) {
                        allOk = false;
                        continue;
                    }
                }
                if (e.contains("tags")) {
                    if (!readTags(e["tags"], d.tags)) {
                        std::cerr << "[DataRegistry] unit '" << id << "' has an unknown tag in " << e["tags"]
                                  << ", entry skipped\n";
                        allOk = false;
                        continue;
                    }
                }
                d.settleSeconds = e.value("settleSeconds", d.settleSeconds);
                d.foldSeconds   = e.value("foldSeconds", d.foldSeconds);
                d.minRange      = e.value("minRange", d.minRange);
                d.bonusVsAir    = e.value("bonusVsAir", d.bonusVsAir);
                d.prefersAir    = e.value("prefersAir", d.prefersAir);
                d.stopsCharges  = e.value("stopsCharges", d.stopsCharges);
                if (d.minRange < 0.0f || d.minRange >= d.attackRange || d.settleSeconds < 0.0f) {
                    std::cerr << "[DataRegistry] unit '" << id << "' needs 0 <= minRange < attackRange and "
                                                                  "settleSeconds >= 0, entry skipped\n";
                    allOk = false;
                    continue;
                }
                if (e.contains("charge")) {
                    const auto& c = e["charge"];
                    d.charge = { c.value("distance", 0.0f), c.value("bonus", 0.0f), c.value("reuseSeconds", 0.0f),
                                 c.value("stunSeconds", 0.0f) };
                    if (!requirePositive("charge.distance", id, d.charge.distance)) { allOk = false; continue; }
                }
                if (e.contains("shieldWall")) {
                    const auto& w = e["shieldWall"];
                    d.shieldWall = { w.value("radius", 0.0f), w.value("stillSeconds", 0.0f), w.value("reduction", 0.0f) };
                    if (!requirePositive("shieldWall.reduction", id, d.shieldWall.reduction)) { allOk = false; continue; }
                }
                if (e.contains("reveal")) {
                    d.reveal = { e["reveal"].value("seconds", 0.0f), e["reveal"].value("reuseSeconds", 0.0f),
                                 e["reveal"].value("onlyMarked", false) };
                    if (!requirePositive("reveal.seconds", id, d.reveal.seconds)) { allOk = false; continue; }
                }
                if (e.contains("huntsAs")) {
                    d.huntsAs = type::TypeId::intern(e["huntsAs"].get<std::string>());
                }
                if (e.contains("ability")) {
                    // An empty name takes the ability away again, for an overlay.
                    const auto name = e["ability"].get<std::string>();
                    d.ability = name.empty() ? type::TypeId {} : type::TypeId::intern(name);
                    if (!name.empty() && !ability(d.ability)) {
                        std::cerr << "[DataRegistry] unit '" << id << "' has the unknown ability '" << d.ability.str()
                                  << "', skipped\n";
                        d.ability = {};
                        allOk = false;
                    }
                }
                if (e.contains("poison")) {
                    d.poison = { e["poison"].value("perSecond", 0.0f), e["poison"].value("seconds", 0.0f) };
                    if (!requirePositive("poison.perSecond", id, d.poison.perSecond)) { allOk = false; continue; }
                }
                if (e.contains("burn")) {
                    d.burn = { e["burn"].value("perSecond", 0.0f), e["burn"].value("seconds", 0.0f) };
                    if (!requirePositive("burn.perSecond", id, d.burn.perSecond)) { allOk = false; continue; }
                }
                if (e.contains("slow")) {
                    const auto& s = e["slow"];
                    d.slow = { s.value("share", 0.0f), s.value("seconds", 0.0f), s.value("reuseSeconds", 0.0f),
                               s.value("onlyAir", false), s.value("onlyMarked", false), s.value("everyHits", 0) };
                    if (!requirePositive("slow.share", id, d.slow.share) ||
                        !requirePositive("1 - slow.share", id, 1.0f - d.slow.share)) { allOk = false; continue; }
                }
                if (e.contains("pursuit")) {
                    d.pursuit = { e["pursuit"].value("hpShare", 0.0f), e["pursuit"].value("speed", 0.0f) };
                    if (!requirePositive("pursuit.speed", id, d.pursuit.speed)) { allOk = false; continue; }
                }
                if (e.contains("recovery")) {
                    d.recovery = recoveryFrom(e["recovery"]);
                    if (!requirePositive("recovery.amount or recovery.percent", id, d.recovery.amount + d.recovery.percent.toFloat())) {
                        allOk = false;
                        continue;
                    }
                }
                if (e.contains("light")) {
                    const auto& l = e["light"];
                    d.light = { l.value("radius", 0.0f), l.value("seconds", 0.0f), l.value("everySeconds", 0.0f) };
                    if (!requirePositive("light.radius", id, d.light.radius)) { allOk = false; continue; }
                }
                d.rangeVsLit = e.value("rangeVsLit", d.rangeVsLit);
                if (e.contains("haste")) {
                    d.haste = { e["haste"].value("seconds", 0.0f), e["haste"].value("speed", 0.0f) };
                    if (!requirePositive("haste.speed", id, d.haste.speed)) { allOk = false; continue; }
                }
                if (e.contains("brace")) {
                    d.brace = { e["brace"].value("stillSeconds", 0.0f), e["brace"].value("armor", 0.0f),
                                e["brace"].value("steady", false) };
                    if (!d.brace.any()) {
                        std::cerr << "[DataRegistry] unit '" << id << "' brace needs armor or steady, entry skipped\n";
                        allOk = false;
                        continue;
                    }
                }
                if (e.contains("farSight")) {
                    d.farSight = { e["farSight"].value("stillSeconds", 0.0f), e["farSight"].value("sightRange", 0.0f) };
                    if (!requirePositive("farSight.sightRange", id, d.farSight.sightRange)) { allOk = false; continue; }
                }
                if (e.contains("burst")) {
                    const auto& b = e["burst"];
                    d.burst = { b.value("radius", 0.0f), b.value("seconds", 0.0f), b.value("everySeconds", 0.0f),
                                b.value("slowShare", 0.0f), b.value("rangeCut", 0.0f) };
                    if (!requirePositive("burst.radius", id, d.burst.radius)) { allOk = false; continue; }
                }
                if (e.contains("breach")) {
                    d.breach = { e["breach"].value("everyHits", 0), e["breach"].value("bonus", 0.0f) };
                    if (!requirePositive("breach.everyHits", id, d.breach.everyHits)) { allOk = false; continue; }
                }
                d.wreckingHaste = e.value("wreckingHaste", d.wreckingHaste);
                d.hauls         = e.value("hauls", d.hauls);
                d.lifeSeconds   = e.value("lifeSeconds", d.lifeSeconds);
                if (e.contains("summons")) {
                    // Looked up below, once every unit is known.
                    const auto& s = e["summons"];
                    d.summons = { type::TypeId::intern(s.value("kind", std::string {})), s.value("radius", 0.0f),
                                  s.value("everySeconds", 0.0f), s.value("mostEach", 0), s.value("mostInAll", 0) };
                    if (!requirePositive("summons.radius", id, d.summons.radius) ||
                        !requirePositive("summons.mostEach", id, d.summons.mostEach) ||
                        !requirePositive("summons.mostInAll", id, d.summons.mostInAll)) { allOk = false; continue; }
                }
                if (e.contains("drain")) {
                    d.drain = { e["drain"].value("share", 0.0f), e["drain"].value("most", 0.0f) };
                    if (!requirePositive("drain.share", id, d.drain.share)) { allOk = false; continue; }
                }
                if (e.contains("scent")) {
                    d.scent = { e["scent"].value("radius", 0.0f), e["scent"].value("speed", 0.0f) };
                    if (!requirePositive("scent.speed", id, d.scent.speed)) { allOk = false; continue; }
                }
                if (e.contains("lastStand")) {
                    d.lastStand = { e["lastStand"].value("hpShare", 0.0f), e["lastStand"].value("armor", 0.0f) };
                    if (!requirePositive("lastStand.armor", id, d.lastStand.armor)) { allOk = false; continue; }
                }
                if (e.contains("gathering")) {
                    const auto gathering = gatheringFrom(e["gathering"]);
                    if (!gathering || !e.value("canGather", false)) {
                        std::cerr << "[DataRegistry] unit '" << id << "': wrong gathering, or it is no worker, entry skipped\n";
                        allOk = false;
                        continue;
                    }
                    d.gathering = *gathering;
                }
                d.canBeHealed = e.value("canBeHealed", d.canBeHealed);
                if (!d.canBeHealed && (d.recovery.any() || d.drain.any())) {
                    std::cerr << "[DataRegistry] unit '" << id << "' cannot be healed, but gets HP back by itself, entry skipped\n";
                    allOk = false;
                    continue;
                }
                d.isPact = e.value("isPact", d.isPact);
                if (e.contains("arrival")) {
                    const auto& a = e["arrival"];
                    auto& to = d.arrival;
                    to = { .seconds = a.value("seconds", 0.0f), .armor = a.value("armor", 0.0f),
                           .pierceCut = a.value("pierceCut", 0.0f), .firstShotRange = a.value("firstShotRange", 0.0f),
                           .dash = a.value("dash", 0.0f), .omenSeconds = a.value("omenSeconds", 0.0f),
                           .radius = a.value("radius", 0.0f), .slowShare = a.value("slowShare", 0.0f),
                           .slowSeconds = a.value("slowSeconds", 0.0f), .damage = a.value("damage", 0.0f),
                           .buildingShare = a.value("buildingShare", 1.0f) };
                    if (a.contains("firstBlast")) {
                        const auto& b = a["firstBlast"];
                        to.firstBlast.outer = b.value("radius", 0.0f);
                        to.firstBlast.share = b.value("share", 0.0f);
                        to.firstBlast.maxOthers = b.value("maxOthers", 0);
                        if (!requirePositive("arrival.firstBlast.radius", id, to.firstBlast.outer) ||
                            !requirePositive("arrival.firstBlast.share", id, to.firstBlast.share)) { allOk = false; continue; }
                    }
                    if ((to.omenSeconds > 0.0f && !requirePositive("arrival.radius", id, to.radius)) ||
                        (to.omenSeconds <= 0.0f && !to.firstBlast.any() && !requirePositive("arrival.seconds", id, to.seconds))) {
                        allOk = false;
                        continue;
                    }
                }
                if (e.contains("nearGate")) {
                    d.nearGate = { e["nearGate"].value("radius", 0.0f), e["nearGate"].value("armor", 0.0f) };
                    if (!requirePositive("nearGate.radius", id, d.nearGate.radius)) { allOk = false; continue; }
                }
                d.unitsPerOrder = e.value("unitsPerOrder", d.unitsPerOrder);
                if (!requirePositive("unitsPerOrder", id, d.unitsPerOrder)) { allOk = false; continue; }
                // Looked up below, once every unit is known.
                if (e.contains("convertsFrom")) {
                    d.convertsFrom = type::TypeId::intern(e["convertsFrom"].get<std::string>());
                }
                d.isRefit = e.value("isRefit", d.isRefit);
                if (e.contains("fusedFrom")) {
                    const auto& from = e["fusedFrom"];
                    if (!from.is_array() || from.size() != 2 || from[0] == from[1]) {
                        std::cerr << "[DataRegistry] unit '" << id << "' fusedFrom must name two different units, "
                                                                      "entry skipped\n";
                        allOk = false;
                        continue;
                    }
                    d.fusedFrom = { type::TypeId::intern(from[0].get<std::string>()),
                                    type::TypeId::intern(from[1].get<std::string>()) };
                }
                // 능력 플래그 — 씨드 기본값 위에 덮어쓴다 (docs/06-DATA-SCHEMA.md)
                d.canGather           = e.value("canGather", d.canGather);
                d.canBuild            = e.value("canBuild", d.canBuild);
                d.autoAcquiresTargets = e.value("autoAcquiresTargets", d.autoAcquiresTargets);
                d.countsAsArmy        = e.value("countsAsArmy", d.countsAsArmy);
                // requirements: building string ids that must be completed to train
                // this unit (checked below). Upgrades have no ids defined yet.
                if (e.contains("requirements")) {
                    d.requirement.requiredBuildings = requirementsFrom(e["requirements"]);
                }
                d.goldCost      = e.value("goldCost", d.goldCost);
                d.manaCost      = e.value("manaCost", d.manaCost);
                d.foodCost      = e.value("foodCost", d.foodCost);
                if (!requirePositive("maxHp", id, d.maxHp)) { allOk = false; continue; }
                if (!requirePositive("sightRange", id, d.sightRange)) { allOk = false; continue; }
                if (!requirePositive("acquisitionRange", id, d.acquisitionRange)) { allOk = false; continue; }
                if (!requirePositive("collisionRadius", id, d.collisionRadius)) { allOk = false; continue; }
                m_units[tid.index()] = d;
                ++unitCount;
            }
            // Made of itself or of something that has to be made first, it could never be ordered.
            for (const auto id : unitTypeIds()) {
                auto& d = m_units[id.index()];
                if (!d.convertsFrom.valid()) continue;
                const auto* base = unit(d.convertsFrom);
                if (!base || base->convertsFrom.valid()) {
                    std::cerr << "[DataRegistry] unit '" << id.str() << "' cannot be made of '"
                              << d.convertsFrom.str() << "' (unknown, or made of another), skipped\n";
                    d.convertsFrom = {};
                    allOk = false;
                }
            }
            // Without an end they would pile up, since they cost nothing.
            for (const auto id : unitTypeIds()) {
                auto& d = m_units[id.index()];
                if (!d.summons.any()) continue;
                const auto* kind = unit(d.summons.kind);
                if (!kind || kind->lifeSeconds <= 0.0f) {
                    std::cerr << "[DataRegistry] unit '" << id.str() << "' summons '" << d.summons.kind.str()
                              << "', which is unknown or has no lifeSeconds, skipped\n";
                    d.summons = {};
                    allOk = false;
                }
            }
            m_fusions.clear();
            for (const auto id : unitTypeIds()) {
                auto& d = m_units[id.index()];
                if (!d.isFusion()) continue;
                const bool known = std::ranges::all_of(d.fusedFrom, [this](const type::TypeId part) {
                    const auto* base = unit(part);
                    return base && !base->isFusion() && base->domain == MovementDomain::Ground;
                });
                if (known) {
                    m_fusions.push_back(id);
                } else {
                    std::cerr << "[DataRegistry] unit '" << id.str() << "' is fused from an unknown unit, a flyer or "
                                                                        "another fusion, skipped\n";
                    d.fusedFrom = {};
                    allOk = false;
                }
            }
        } else {
            allOk = false;
        }

        // ----- Buildings -----
        if (json doc; readJsonFile(base + "buildings.json", doc)) {
            for (const auto& e : doc.value("buildings", json::array())) {
                const auto id = e.value("id", std::string{});
                if (id.empty()) {
                    std::cerr << "[DataRegistry] building entry without an id, skipped\n";
                    allOk = false;
                    continue;
                }
                const auto tid = type::TypeId::intern(id);
                BuildingStaticData d;
                if (const auto it = m_buildings.find(tid.index()); it != m_buildings.end()) {
                    d = it->second;
                } else {
                    // 유닛과 같다. 안 적은 필드는 BuildingStaticData 의 기본값이다. 병영에서
                    // 가져오면 생산 목록과 선행 건물이 말없이 따라온다.
                    d.displayName = id;
                    std::cout << "[DataRegistry] new building id '" << id << "' registered\n";
                }
                d.typeId = tid;
                d.displayName     = e.value("displayName", d.displayName);
                d.portrait        = e.value("portrait", d.portrait);
                d.maxHp           = e.value("maxHp", d.maxHp);
                d.footprintWidth  = e.value("footprintWidth", d.footprintWidth);
                d.footprintHeight = e.value("footprintHeight", d.footprintHeight);
                d.sizeClass       = e.value("sizeClass", d.sizeClass);
                allOk = readClickBox(e, id, d.clickBox) && allOk;
                d.sightRange      = e.value("sightRange", d.sightRange);
                d.buildTimeSeconds= e.value("buildTimeSeconds", d.buildTimeSeconds);
                d.goldCost        = e.value("goldCost", d.goldCost);
                d.manaCost        = e.value("manaCost", d.manaCost);
                d.providesSupply  = e.value("providesSupply", d.providesSupply);
                d.isDropOff       = e.value("isDropOff", d.isDropOff);
                d.isMainBuilding  = e.value("isMainBuilding", d.isMainBuilding);
                d.isResearch      = e.value("isResearch", d.isResearch);
                d.hotkey          = e.value("hotkey", d.hotkey);
                if (!d.hotkey.empty() && (d.hotkey.size() != 1 || d.hotkey[0] < 'A' || d.hotkey[0] > 'Z')) {
                    std::cerr << "[DataRegistry] building '" << id << "': hotkey has to be one letter from A to Z\n";
                    allOk = false;
                    d.hotkey.clear();
                }
                d.trainSlots      = e.value("trainSlots", d.trainSlots);
                if (!requirePositive("trainSlots", id, d.trainSlots)) { allOk = false; continue; }
                if (e.contains("rest")) {
                    const auto& r = e["rest"];
                    d.rest = { type::TypeId::intern(r.value("huntsAs", std::string {})), r.value("radius", 0.0f), recoveryFrom(r) };
                    if (!requirePositive("rest.radius", id, d.rest.radius)) { allOk = false; continue; }
                }
                d.quickSplitRadius = e.value("quickSplitRadius", d.quickSplitRadius);
                d.dockRadius       = e.value("dockRadius", d.dockRadius);
                d.autoRepairRadius = e.value("autoRepairRadius", d.autoRepairRadius);
                d.storesRemains    = e.value("storesRemains", d.storesRemains);
                if (e.contains("remainsEvery")) {
                    d.remainsEvery = { e["remainsEvery"].value("seconds", 0.0f), e["remainsEvery"].value("upTo", 0) };
                    if (!requirePositive("remainsEvery.seconds", id, d.remainsEvery.seconds)) { allOk = false; continue; }
                }
                if (e.contains("remainsHurry")) {
                    d.remainsHurry = { e["remainsHurry"].value("remains", 0), e["remainsHurry"].value("share", 0.0f) };
                    if (!requirePositive("remainsHurry.remains", id, d.remainsHurry.remains) ||
                        !requirePositive("1 - remainsHurry.share", id, 1.0f - d.remainsHurry.share)) { allOk = false; continue; }
                }
                d.deliversEvery = e.value("deliversEvery", d.deliversEvery);
                if (e.contains("descent")) {
                    const auto& g = e["descent"];
                    d.descent = { g.value("reach", 0.0f), g.value("omenSeconds", 0.0f), g.value("food", 0),
                                  g.value("restSeconds", 0.0f), g.value("retrySeconds", 0.0f) };
                    if (!requirePositive("descent.reach", id, d.descent.reach) ||
                        !requirePositive("descent.omenSeconds", id, d.descent.omenSeconds) ||
                        !requirePositive("descent.food", id, d.descent.food)) { allOk = false; continue; }
                }
                if (e.contains("restores")) {
                    const auto& r = e["restores"];
                    d.restores = { {}, r.value("perSecond", 0.0f), r.value("hpPerGold", 1) };
                    if (!requirePositive("restores.perSecond", id, d.restores.perSecond) ||
                        !requirePositive("restores.hpPerGold", id, d.restores.hpPerGold)) { allOk = false; continue; }
                    for (const auto& uid : r.value("kinds", json::array())) {
                        if (const auto* kind = unitById(uid.get<std::string>())) {
                            d.restores.kinds.push_back(kind->typeId);
                        } else {
                            std::cerr << "[DataRegistry] building '" << id << "' restores unknown unit " << uid << ", skipped\n";
                            allOk = false;
                        }
                    }
                }
                if (e.contains("attunes")) {
                    const auto& a = e["attunes"];
                    d.attunes = { {}, a.value("manaCost", 0), a.value("seconds", 0.0f) };
                    if (!requirePositive("attunes.seconds", id, d.attunes.seconds)) { allOk = false; continue; }
                    for (const auto& uid : a.value("kinds", json::array())) {
                        if (const auto* kind = unitById(uid.get<std::string>())) {
                            d.attunes.kinds.push_back(kind->typeId);
                        } else {
                            std::cerr << "[DataRegistry] building '" << id << "' attunes unknown unit " << uid << ", skipped\n";
                            allOk = false;
                        }
                    }
                }
                if (e.contains("extracts")) {
                    const auto* node = resourceById(e["extracts"].get<std::string>());
                    if (!node) {
                        std::cerr << "[DataRegistry] building '" << id << "' extracts unknown resource "
                                  << e["extracts"] << ", skipped\n";
                        allOk = false;
                        continue;
                    }
                    d.extracts = node->resourceType;
                }
                // produces: list of unit string ids. units.json is read first, so a unit that
                // only the data knows is found too. Unknown ids are skipped.
                if (e.contains("produces")) {
                    d.produces.clear();
                    for (const auto& uid : e["produces"]) {
                        if (const auto* produced = unitById(uid.get<std::string>())) {
                            d.produces.push_back(produced->typeId);
                        } else {
                            std::cerr << "[DataRegistry] building '" << id << "' produces unknown unit '"
                                      << uid << "', skipped\n";
                            allOk = false;
                        }
                    }
                }
                // requirements: list of building string ids (checked below).
                if (e.contains("requirements")) {
                    d.requirements = requirementsFrom(e["requirements"]);
                }
                if (!requirePositive("maxHp", id, d.maxHp)) { allOk = false; continue; }
                if (!requirePositive("footprintWidth", id, d.footprintWidth)) { allOk = false; continue; }
                if (!requirePositive("footprintHeight", id, d.footprintHeight)) { allOk = false; continue; }
                if (e.contains("sizeClass") && !requirePositive("sizeClass", id, d.sizeClass)) { allOk = false; continue; }
                if (e.contains("sightRange") && !requirePositive("sightRange", id, d.sightRange)) {
                    allOk = false;
                    continue;
                }
                m_buildings[tid.index()] = d;
                ++buildingCount;
            }
        } else {
            allOk = false;
        }

        // A prerequisite may come later in the file, and units.json is read before any building.
        // So the names are looked up only now. Unknown ones are dropped, or nothing could meet them.
        const auto dropUnknown = [&](const char* kind, const type::TypeId owner, std::vector<AnyBuilding>& required) {
            for (auto& group : required) {
                std::erase_if(group, [&](const type::TypeId needed) {
                    if (building(needed)) return false;
                    std::cerr << "[DataRegistry] " << kind << " '" << owner.str() << "' requires unknown building '"
                              << needed.str() << "', skipped\n";
                    allOk = false;
                    return true;
                });
            }
            std::erase_if(required, [](const AnyBuilding& group) { return group.empty(); });
        };
        for (const auto id : unitTypeIds()) dropUnknown("unit", id, m_units[id.index()].requirement.requiredBuildings);
        for (const auto id : buildingTypeIds()) dropUnknown("building", id, m_buildings[id.index()].requirements);

        // ----- Research, which names units and buildings -----
        allOk = loadResearch(base + "tech.json") && allOk;

        // ----- Races -----
        if (json doc; readJsonFile(base + "races.json", doc)) {
            for (const auto& e : doc.value("races", json::array())) {
                const auto id = e.value("id", std::string{});
                if (id.empty()) {
                    std::cerr << "[DataRegistry] race entry without an id, skipped\n";
                    allOk = false;
                    continue;
                }
                RaceStaticData d;
                const auto known = std::ranges::find(m_races, type::TypeId::intern(id), &RaceStaticData::typeId);
                if (known != m_races.end()) {
                    d = *known;
                } else {
                    d.typeId = type::TypeId::intern(id);
                    d.displayName = id;
                }
                d.displayName = e.value("displayName", d.displayName);
                if (e.contains("buildings")) {
                    d.buildings.clear();
                    for (const auto& bid : e["buildings"]) {
                        if (const auto* listed = buildingById(bid.get<std::string>())) {
                            d.buildings.push_back(listed->typeId);
                        } else {
                            std::cerr << "[DataRegistry] race '" << id << "' lists unknown building "
                                      << bid << ", skipped\n";
                            allOk = false;
                        }
                    }
                }
                if (e.contains("buildingRepair")) {
                    if (const auto rule = buildingRepairFrom(id, e["buildingRepair"])) d.buildingRepair = *rule;
                    else allOk = false;
                }
                const json standIns = e.value("standIns", json::object());
                for (const auto& [onMap, own] : standIns.items()) {
                    const auto ownId = own.get<std::string>();
                    const auto* unitOnMap = unitById(onMap);
                    const auto* ownUnit = unitById(ownId);
                    const auto* buildingOnMap = buildingById(onMap);
                    const auto* ownBuilding = buildingById(ownId);
                    if (unitOnMap && ownUnit) {
                        d.standIns[unitOnMap->typeId.index()] = ownUnit->typeId;
                    } else if (buildingOnMap && ownBuilding) {
                        d.standIns[buildingOnMap->typeId.index()] = ownBuilding->typeId;
                    } else {
                        std::cerr << "[DataRegistry] race '" << id << "': '" << ownId << "' cannot stand in for '"
                                  << onMap << "' (unknown, or not both units or both buildings), skipped\n";
                        allOk = false;
                    }
                }
                if (d.buildings.empty()) {
                    std::cerr << "[DataRegistry] race '" << id << "' has nothing to build, skipped\n";
                    allOk = false;
                    continue;
                }
                if (known != m_races.end()) {
                    *known = std::move(d);
                } else {
                    m_races.push_back(std::move(d));
                }
            }
        } else {
            allOk = false;
        }

        linkConversions();
        allOk = linkBuildingRepairs() && allOk;

        // ----- Resources -----
        if (json doc; readJsonFile(base + "resources.json", doc)) {
            for (const auto& e : doc.value("resources", json::array())) {
                const auto id = e.value("id", std::string{});
                if (id.empty()) {
                    std::cerr << "[DataRegistry] resource entry without an id, skipped\n";
                    allOk = false;
                    continue;
                }
                const auto tid = type::TypeId::intern(id);
                ResourceStaticData d;
                if (const auto it = m_resources.find(tid.index()); it != m_resources.end()) {
                    d = it->second;
                } else {
                    d = defaultResourceStaticDataFor(ResourceType::Gold);
                    d.displayName = id;
                    std::cout << "[DataRegistry] new resource id '" << id << "' registered\n";
                }
                d.typeId = tid;
                d.displayName          = e.value("displayName", d.displayName);
                d.initialAmount        = e.value("initialAmount", d.initialAmount);
                d.gatherAmountPerTrip  = e.value("gatherAmountPerTrip", d.gatherAmountPerTrip);
                d.gatherDurationSeconds= e.value("gatherDurationSeconds", d.gatherDurationSeconds);
                d.maxGatherers         = e.value("maxGatherers", d.maxGatherers);
                d.gatherAmountWhenDepleted = e.value("gatherAmountWhenDepleted", d.gatherAmountWhenDepleted);
                d.needsExtractor       = e.value("needsExtractor", d.needsExtractor);
                d.footprintWidth       = e.value("footprintWidth", d.footprintWidth);
                d.footprintHeight      = e.value("footprintHeight", d.footprintHeight);
                allOk = readClickBox(e, id, d.clickBox) && allOk;
                if (!requirePositive("initialAmount", id, d.initialAmount)) { allOk = false; continue; }
                if (!requirePositive("footprintWidth", id, d.footprintWidth)) { allOk = false; continue; }
                if (!requirePositive("footprintHeight", id, d.footprintHeight)) { allOk = false; continue; }
                m_resources[tid.index()] = d;
                ++resourceCount;
            }
        } else {
            allOk = false;
        }

        // The building takes the exact place of the node, so both have to cover the same tiles.
        for (const auto id : buildingTypeIds()) {
            const auto& d = m_buildings[id.index()];
            if (!d.extracts) continue;
            const auto& node = resource(*d.extracts);
            if (d.footprintWidth != node.footprintWidth || d.footprintHeight != node.footprintHeight) {
                std::cerr << "[DataRegistry] building '" << id.str() << "' has another footprint than the resource '"
                          << node.typeId.str() << "' it extracts\n";
                allOk = false;
            }
        }

        // ----- Sprites / animations -----
        int spriteCount = 0;
        if (json doc; readJsonFile(base + "animations.json", doc)) {
            // A readable file is authoritative: drop the seeded clips so entries
            // removed from JSON are actually gone (add/remove/change via data).
            m_sprites.clear();
            m_unitSpriteSets.clear();
            // Bind to named objects: .items() on a temporary json would dangle.
            const json sets = doc.value("unitSpriteSets", json::object());
            for (const auto& [id, set] : sets.items()) {
                m_unitSpriteSets[id] = set.get<std::string>();
            }
            const json sprites = doc.value("sprites", json::object());
            for (const auto& [key, e] : sprites.items()) {
                // Merge over any seeded default for this key so partial overrides work.
                SpriteClip c = m_sprites.count(key) ? m_sprites[key] : SpriteClip{};
                c.texture     = e.value("texture", c.texture);
                c.frameCount  = e.value("frameCount", c.frameCount);
                c.fps         = e.value("fps", c.fps);
                c.sourceX     = e.value("sourceX", c.sourceX);
                c.sourceY     = e.value("sourceY", c.sourceY);
                c.sourceW     = e.value("sourceW", c.sourceW);
                c.sourceH     = e.value("sourceH", c.sourceH);
                c.displayW    = e.value("displayW", c.displayW);
                c.displayH    = e.value("displayH", c.displayH);
                c.anchorX     = e.value("anchorX", c.anchorX);
                c.anchorY     = e.value("anchorY", c.anchorY);
                c.trim        = e.value("trim", c.trim);
                c.shadowW     = e.value("shadowW", c.shadowW);
                c.launchHeight = e.value("launchHeight", c.launchHeight);
                c.hitFrame    = e.value("hitFrame", c.hitFrame);
                if (c.hitFrame >= c.frameCount) {
                    std::cerr << "[DataRegistry] sprite '" << key << "' has no frame " << c.hitFrame
                              << " for its hitFrame, ignored\n";
                    c.hitFrame = -1;
                    allOk = false;
                }
                if (c.texture.empty()) {
                    std::cerr << "[DataRegistry] sprite '" << key << "' has no texture, skipped\n";
                    allOk = false;
                    continue;
                }
                m_sprites[key] = std::move(c);
                ++spriteCount;
            }
        } else {
            allOk = false;
        }

        allOk = loadVisualScale(base + "visual_scale.json") && allOk;

        // ----- Land and props -----
        allOk = loadTerrain(base + "terrain.json") && allOk;

        // ----- On-screen text -----
        if (json doc; readJsonFile(base + "strings/ko.json", doc)) {
            const json strings = doc.value("strings", json::object());
            for (const auto& [key, text] : strings.items()) {
                if (!text.is_string()) {
                    std::cerr << "[DataRegistry] string '" << key << "' is not text, skipped\n";
                    allOk = false;
                    continue;
                }
                m_texts[key] = text.get<std::string>();
            }
        } else {
            allOk = false;
        }

        std::cout << "[DataRegistry] loaded " << unitCount << " units, "
                  << buildingCount << " buildings, " << m_races.size() << " races, " << resourceCount
                  << " resources, " << spriteCount << " sprites from " << dir
                  << (allOk ? "" : " (with warnings)") << std::endl;
        return allOk;
    }

    bool DataRegistry::loadVisualScale(const std::string& path) {
        constexpr float kLeast = 0.5f, kMost = 3.0f;
        bool ok = true;
        json doc = json::object();
        // Without the file everything keeps the size of animations.json.
        if (std::filesystem::exists(path) && !readJsonFile(path, doc)) ok = false;
        const auto warn = [&](const std::string& id, const std::string& what) {
            std::cerr << "[DataRegistry] visual_scale '" << id << "': " << what << ", ignored\n";
            ok = false;
        };
        const auto readScale = [&](const std::string& id, const json& value) -> std::optional<float> {
            // Written so that NaN is refused too.
            if (value.is_number() && value.get<float>() >= kLeast && value.get<float>() <= kMost) return value.get<float>();
            warn(id, "a scale is a number from 0.5 to 3");
            return std::nullopt;
        };
        std::unordered_map<std::string, float> categories;
        const json named = doc.value("categories", json::object());
        for (const auto& [name, value] : named.items()) {
            if (const auto scale = readScale(name, value)) categories[name] = *scale;
        }
        const auto scaleOf = [&](const std::string& id, const json& entry) {
            if (entry.is_object() && entry.contains("scale")) {
                if (const auto own = readScale(id, entry["scale"])) return *own;
            }
            const std::string category = entry.is_string() ? entry.get<std::string>()
                : entry.is_object() ? entry.value("category", std::string {}) : std::string {};
            const auto it = categories.find(category);
            if (it != categories.end()) return it->second;
            if (!(entry.is_object() && entry.contains("scale"))) warn(id, "there is no category '" + category + "'");
            return 1.0f;
        };
        const auto enlarge = [&](const std::string& key, const float scale) {
            const auto it = m_sprites.find(key);
            if (it != m_sprites.end()) it->second = it->second.scaledTo(scale);
        };

        const json buildings = doc.value("buildings", json::object());
        for (const auto& [id, entry] : buildings.items()) {
            if (!building(type::TypeId::intern(id))) warn(id, "there is no such building");
        }
        for (const auto type : buildingTypeIds()) {
            const std::string id { type.str() };
            const auto entry = buildings.find(id);
            // Data on top of other data keeps the scale that is there.
            const auto* drawn = sprite("building." + id + ".blue");
            const float scale = entry != buildings.end() ? scaleOf(id, *entry) : drawn ? drawn->visualScale : 1.0f;
            const auto* race = raceBuilding(type);
            for (const std::string team : { "blue", "red" }) {
                enlarge("building." + id + "." + team, scale);
                if (!race) continue;
                // A race has one site and one ruin for each size. Every building takes them in its own scale, or they
                // would change their size when it is finished or falls.
                for (const std::string stage : { "site.", "ruin." }) {
                    const auto shared = m_sprites.find(stage + std::string(race->typeId.str()) + "." +
                        std::to_string(buildingOrDefault(type).pictureSize()) + "." + team);
                    if (shared == m_sprites.end()) continue;
                    auto own = shared->second.scaledTo(scale);  // first: the insertion moves what `shared` points to
                    m_sprites.insert_or_assign(stage + id + "." + team, std::move(own));
                }
            }
        }

        const json resources = doc.value("resources", json::object());
        for (const auto& [id, entry] : resources.items()) {
            if (!resource(type::TypeId::intern(id))) {
                warn(id, "there is no such resource");
                continue;
            }
            // All stages of a pile alike, or it would jump when it shrinks.
            const float scale = scaleOf(id, entry);
            const std::string key = "resource." + id;
            for (auto& [name, clip] : m_sprites) {
                if (name == key || name.starts_with(key + ".")) clip = clip.scaledTo(scale);
            }
        }
        return ok;
    }

    const UnitStaticData& DataRegistry::unit(const ::rts::UnitType type) const {
        // enum 판은 얇은 어댑터다: enum -> TypeId -> 데이터.
        if (const auto* d = unit(typeIdFor(type))) {
            return *d;
        }
        static const UnitStaticData fallback = defaultUnitStaticDataFor(::rts::UnitType::Warrior);
        return fallback;
    }

    const BuildingStaticData& DataRegistry::building(const model::BuildingType type) const {
        if (const auto* d = building(typeIdFor(type))) {
            return *d;
        }
        static const BuildingStaticData fallback =
            defaultBuildingStaticDataFor(model::BuildingType::Barracks);
        return fallback;
    }

    const ResourceStaticData& DataRegistry::resource(const ResourceType type) const {
        if (const auto* d = resource(typeIdFor(type))) {
            return *d;
        }
        static const ResourceStaticData fallback = defaultResourceStaticDataFor(ResourceType::Gold);
        return fallback;
    }

    const UnitStaticData* DataRegistry::unit(const type::TypeId id) const {
        if (!id.valid()) return nullptr;
        const auto it = m_units.find(id.index());
        return it == m_units.end() ? nullptr : &it->second;
    }

    const UnitStaticData& DataRegistry::unitOrDefault(const type::TypeId id) const {
        const auto* d = unit(id);
        return d ? *d : unit(::rts::UnitType::Warrior);
    }

    const BuildingStaticData* DataRegistry::building(const type::TypeId id) const {
        if (!id.valid()) return nullptr;
        const auto it = m_buildings.find(id.index());
        return it == m_buildings.end() ? nullptr : &it->second;
    }

    const BuildingStaticData& DataRegistry::buildingOrDefault(const type::TypeId id) const {
        const auto* d = building(id);
        return d ? *d : building(model::BuildingType::Barracks);
    }

    const RaceStaticData* DataRegistry::race(const type::TypeId id) const {
        const auto it = std::ranges::find(m_races, id, &RaceStaticData::typeId);
        return it == m_races.end() ? nullptr : &*it;
    }

    const RaceStaticData& DataRegistry::raceOrDefault(const type::TypeId id) const {
        const auto* d = race(id);
        return d ? *d : m_races.front();
    }

    const AbilityData* DataRegistry::ability(const type::TypeId id) const {
        if (!id.valid()) return nullptr;
        const auto found = m_abilities.find(id.index());
        return found == m_abilities.end() ? nullptr : &found->second;
    }

    bool DataRegistry::usesPacts(const RaceStaticData& race) const {
        return std::ranges::any_of(race.buildings, [this](const type::TypeId building) {
            return buildingOrDefault(building).deliversEvery > 0.0f;
        });
    }

    bool DataRegistry::usesRemains(const RaceStaticData& race) const {
        return std::ranges::any_of(race.buildings, [this](const type::TypeId building) {
            return std::ranges::any_of(buildingOrDefault(building).produces, [this](const type::TypeId kind) {
                return unitOrDefault(kind).usesRemains();
            });
        });
    }

    const RaceStaticData* DataRegistry::raceBuilding(const type::TypeId building) const {
        const auto it = std::ranges::find_if(m_races, [building](const RaceStaticData& race) {
            return std::ranges::contains(race.buildings, building);
        });
        return it == m_races.end() ? nullptr : &*it;
    }

    bool DataRegistry::producesArmy(const BuildingStaticData& building) const {
        // A hall that also trains scouts is still a hall.
        return !building.isMainBuilding && std::ranges::any_of(building.produces, [this](const type::TypeId unit) {
            return unitOrDefault(unit).countsAsArmy;
        });
    }

    const ResourceStaticData* DataRegistry::resource(const type::TypeId id) const {
        if (!id.valid()) return nullptr;
        const auto it = m_resources.find(id.index());
        return it == m_resources.end() ? nullptr : &it->second;
    }

    type::TypeId DataRegistry::typeIdFor(const ::rts::UnitType type) const {
        const auto it = m_unitTypeIds.find(type);
        return it == m_unitTypeIds.end() ? type::TypeId {} : it->second;
    }

    type::TypeId DataRegistry::typeIdFor(const model::BuildingType type) const {
        const auto it = m_buildingTypeIds.find(type);
        return it == m_buildingTypeIds.end() ? type::TypeId {} : it->second;
    }

    type::TypeId DataRegistry::typeIdFor(const ResourceType type) const {
        const auto it = m_resourceTypeIds.find(type);
        return it == m_resourceTypeIds.end() ? type::TypeId {} : it->second;
    }

    std::optional<::rts::UnitType> DataRegistry::unitEnumFor(const type::TypeId id) const {
        const auto it = m_unitByTypeId.find(id.index());
        if (it == m_unitByTypeId.end()) return std::nullopt;
        return it->second;
    }

    std::optional<ResourceType> DataRegistry::resourceEnumFor(const type::TypeId id) const {
        const auto it = m_resourceByTypeId.find(id.index());
        if (it == m_resourceByTypeId.end()) return std::nullopt;
        return it->second;
    }

    const UnitStaticData* DataRegistry::unitById(const std::string& id) const {
        // 정규 id 가 먼저다 — enum 에 없는 새 유닛도 이 경로로 찾힌다.
        if (const auto tid = type::TypeId::find(id)) {
            if (const auto* d = unit(*tid)) {
                return d;
            }
        }
        // 그 다음 별칭("lancer" 같은 옛 이름).
        const auto it = m_unitIds.find(id);
        return it == m_unitIds.end() ? nullptr : &unit(it->second);
    }

    const BuildingStaticData* DataRegistry::buildingById(const std::string& id) const {
        const auto tid = type::TypeId::find(id);
        return tid ? building(*tid) : nullptr;
    }

    const ResourceStaticData* DataRegistry::resourceById(const std::string& id) const {
        if (const auto tid = type::TypeId::find(id)) {
            if (const auto* d = resource(*tid)) return d;
        }
        const auto it = m_resourceIds.find(id);
        return it == m_resourceIds.end() ? nullptr : &resource(it->second);
    }

    namespace {
        // id 문자열 오름차순. 진단 출력이 기계·실행마다 같아야 한다.
        template <typename MapT>
        std::vector<type::TypeId> sortedIdsOf(const MapT& byIndex) {
            std::vector<type::TypeId> out;
            out.reserve(byIndex.size());
            for (const auto& [index, data] : byIndex) {
                if (data.typeId.valid()) out.push_back(data.typeId);
            }
            std::sort(out.begin(), out.end(), [](const type::TypeId a, const type::TypeId b) {
                return a.str() < b.str();
            });
            return out;
        }
    }

    std::vector<type::TypeId> DataRegistry::unitTypeIds() const { return sortedIdsOf(m_units); }
    std::vector<type::TypeId> DataRegistry::abilityIds() const { return sortedIdsOf(m_abilities); }
    std::vector<type::TypeId> DataRegistry::buildingTypeIds() const { return sortedIdsOf(m_buildings); }
    std::vector<type::TypeId> DataRegistry::resourceTypeIds() const { return sortedIdsOf(m_resources); }

    const SpriteClip* DataRegistry::sprite(const std::string& key) const {
        const auto it = m_sprites.find(key);
        return it == m_sprites.end() ? nullptr : &it->second;
    }

    std::string DataRegistry::unitSpriteSet(const std::string& unitId) const {
        const auto it = m_unitSpriteSets.find(unitId);
        return it == m_unitSpriteSets.end() ? unitId : it->second;
    }

    std::string DataRegistry::text(const std::string& key) const {
        const auto it = m_texts.find(key);
        return it == m_texts.end() ? key : it->second;
    }

    void fillIn(std::string& text, const std::string_view placeholder, const std::string& value) {
        if (const auto at = text.find(placeholder); at != std::string::npos) {
            text.replace(at, placeholder.size(), value);
        }
    }

    // ----- Registry-backed free functions declared in the *StaticData headers -----
    UnitStaticData unitStaticDataFor(const ::rts::UnitType type) {
        return DataRegistry::global().unit(type);
    }

    BuildingStaticData buildingStaticDataFor(const model::BuildingType type) {
        return DataRegistry::global().building(type);
    }

    ResourceStaticData resourceStaticDataFor(const ResourceType type) {
        return DataRegistry::global().resource(type);
    }
}

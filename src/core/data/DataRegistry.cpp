#include "core/data/DataRegistry.hpp"

#include <algorithm>
#include <fstream>
#include <iostream>
#include <optional>
#include <vector>
#include <string>

#include <nlohmann/json.hpp>

namespace rts::core::data {
    namespace model = ::rts::core::model;
    using json = nlohmann::json;

    namespace {
        // String id -> internal enum id. The enum is a code concept; JSON refers
        // to it by a stable string. Unknown ids return nullopt (logged by caller).
        std::optional<::rts::UnitType> unitTypeFromId(const std::string& id) {
            if (id == "lancer")  return ::rts::UnitType::Marine;
            if (id == "marine")  return ::rts::UnitType::Marine;
            if (id == "warrior") return ::rts::UnitType::Warrior;
            if (id == "archer")  return ::rts::UnitType::Archer;
            if (id == "worker")  return ::rts::UnitType::Worker;
            return std::nullopt;
        }

        std::optional<model::BuildingType> buildingTypeFromId(const std::string& id) {
            if (id == "town_hall") return model::BuildingType::TownHall;
            if (id == "barracks")  return model::BuildingType::Barracks;
            return std::nullopt;
        }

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
        m_buildingIds = {
            { "town_hall", model::BuildingType::TownHall },
            { "barracks", model::BuildingType::Barracks },
        };
        m_resourceIds = {
            { "gold", ResourceType::Gold },
            { "wood", ResourceType::Wood },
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
            m_buildingByTypeId[tid.index()] = type;
            auto d = defaultBuildingStaticDataFor(type);
            d.typeId = tid;
            m_buildings[tid.index()] = d;
        };
        bindBuilding(model::BuildingType::TownHall, "town_hall");
        bindBuilding(model::BuildingType::Barracks, "barracks");

        const auto bindResource = [this](const ResourceType type, const char* id) {
            const auto tid = type::TypeId::intern(id);
            m_resourceTypeIds[type] = tid;
            m_resourceByTypeId[tid.index()] = type;
            auto d = defaultResourceStaticDataFor(type);
            d.typeId = tid;
            m_resources[tid.index()] = d;
        };
        bindResource(ResourceType::Gold, "gold");
        bindResource(ResourceType::Wood, "wood");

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
            add("idle.axe", "Pawn_Idle Axe.png", 8, 6.f);
            add("idle.gold", "Pawn_Idle Gold.png", 8, 6.f);
            add("idle.hammer", "Pawn_Idle Hammer.png", 8, 6.f);
            add("idle.knife", "Pawn_Idle Knife.png", 8, 6.f);
            add("idle.meat", "Pawn_Idle Meat.png", 8, 6.f);
            add("idle.pickaxe", "Pawn_Idle Pickaxe.png", 8, 6.f);
            add("idle.wood", "Pawn_Idle Wood.png", 8, 6.f);
            add("move", "Pawn_Run.png", 6, 10.f);
            add("move.axe", "Pawn_Run Axe.png", 6, 10.f);
            add("move.gold", "Pawn_Run Gold.png", 6, 10.f);
            add("move.hammer", "Pawn_Run Hammer.png", 6, 10.f);
            add("move.knife", "Pawn_Run Knife.png", 6, 10.f);
            add("move.meat", "Pawn_Run Meat.png", 6, 10.f);
            add("move.pickaxe", "Pawn_Run Pickaxe.png", 6, 10.f);
            add("move.wood", "Pawn_Run Wood.png", 6, 10.f);
            add("attack", "Pawn_Interact Knife.png", 4, 8.f);
            add("attack.knife", "Pawn_Interact Knife.png", 4, 8.f);
            add("attack.hammer", "Pawn_Interact Hammer.png", 3, 8.f);
            add("build", "Pawn_Interact Hammer.png", 3, 8.f);
            add("gather.axe", "Pawn_Interact Axe.png", 6, 8.f);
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

        // One puff that rises and turns to smoke, from small to large.
        auto fireClip = [](std::string texture, const int frameCount) {
            return SpriteClip {
                .texture = std::move(texture), .frameCount = frameCount, .fps = 10.f,
                .sourceX = 0, .sourceY = 0, .sourceW = 64, .sourceH = 64,
                .displayW = 64.f, .displayH = 64.f, .anchorX = 32.f, .anchorY = 64.f,
                .trim = false
            };
        };
        m_sprites["effect.fire.1"] = fireClip("Particle FX/Fire_01.png", 8);
        m_sprites["effect.fire.2"] = fireClip("Particle FX/Fire_02.png", 10);
        m_sprites["effect.fire.3"] = fireClip("Particle FX/Fire_03.png", 12);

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
        m_sprites["resource.wood"] = SpriteClip {
            .texture = "Terrain/Resources/Wood/Wood Resource/Wood Resource.png",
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
        m_sprites["command.hold"] = commandClip("UI Elements/UI Elements/Icons/Icon_05.png");
        m_sprites["command.gather"] = commandClip("UI Elements/UI Elements/Icons/Icon_01.png");
        m_sprites["command.build"] = commandClip("UI Elements/UI Elements/Icons/Icon_06.png");
        m_sprites["command.repair"] = commandClip("Terrain/Resources/Tools/Tool_01.png", true);
        m_sprites["command.attack_move"] = commandClip("UI Elements/UI Elements/Icons/Icon_04.png");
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

    bool DataRegistry::loadFromDirectory(const std::string& dir) {
        const std::string base = dir.empty() || dir.back() == '/' || dir.back() == '\\'
            ? dir
            : dir + "/";

        bool allOk = true;
        int unitCount = 0, buildingCount = 0, resourceCount = 0;

        // ----- Units -----
        if (json doc; readJsonFile(base + "units.json", doc)) {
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
                    // 스탯 기본값은 워리어에서 가져온다. unitType(enum)은 새 유닛에
                    // 대응하는 값이 없으므로 워리어로 남는다 — enum 에 의존하는
                    // 옛 경로(스프라이트 키 등)는 1.6d 에서 사라진다.
                    d = defaultUnitStaticDataFor(::rts::UnitType::Warrior);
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
                d.armorType     = armorTypeFromString(e.value("armorType", std::string{}), d.armorType);
                d.domain        = movementDomainFromString(e.value("domain", std::string{}), d.domain);
                d.attacksGround = e.value("attacksGround", d.attacksGround);
                d.attacksAir    = e.value("attacksAir", d.attacksAir);
                // 능력 플래그 — 씨드 기본값 위에 덮어쓴다 (docs/06-DATA-SCHEMA.md)
                d.canGather           = e.value("canGather", d.canGather);
                d.canBuild            = e.value("canBuild", d.canBuild);
                d.autoAcquiresTargets = e.value("autoAcquiresTargets", d.autoAcquiresTargets);
                d.countsAsArmy        = e.value("countsAsArmy", d.countsAsArmy);
                // requirements: building string ids that must be completed to train
                // this unit (unknown ids skipped). Upgrades have no ids defined yet.
                if (e.contains("requirements")) {
                    d.requirement.requiredBuildings.clear();
                    for (const auto& bid : e["requirements"]) {
                        const auto bt = buildingTypeFromId(bid.get<std::string>());
                        if (bt) {
                            d.requirement.requiredBuildings.push_back(*bt);
                        } else {
                            std::cerr << "[DataRegistry] unit '" << id << "' requires unknown building '"
                                      << bid << "', skipped\n";
                            allOk = false;
                        }
                    }
                }
                d.goldCost      = e.value("goldCost", d.goldCost);
                d.woodCost      = e.value("woodCost", d.woodCost);
                d.foodCost      = e.value("foodCost", d.foodCost);
                if (!requirePositive("maxHp", id, d.maxHp)) { allOk = false; continue; }
                if (!requirePositive("sightRange", id, d.sightRange)) { allOk = false; continue; }
                if (!requirePositive("acquisitionRange", id, d.acquisitionRange)) { allOk = false; continue; }
                if (!requirePositive("collisionRadius", id, d.collisionRadius)) { allOk = false; continue; }
                m_units[tid.index()] = d;
                ++unitCount;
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
                    // enum 대응이 없는 새 건물. buildingType 은 Barracks 로 남으며,
                    // enum 에 기대는 경로(스프라이트 키 등)는 1.6d 에서 사라진다.
                    d = defaultBuildingStaticDataFor(model::BuildingType::Barracks);
                    d.displayName = id;
                    std::cout << "[DataRegistry] new building id '" << id << "' registered\n";
                }
                d.typeId = tid;
                d.displayName     = e.value("displayName", d.displayName);
                d.portrait        = e.value("portrait", d.portrait);
                d.maxHp           = e.value("maxHp", d.maxHp);
                d.footprintWidth  = e.value("footprintWidth", d.footprintWidth);
                d.footprintHeight = e.value("footprintHeight", d.footprintHeight);
                d.sightRange      = e.value("sightRange", d.sightRange);
                d.buildTimeSeconds= e.value("buildTimeSeconds", d.buildTimeSeconds);
                d.goldCost        = e.value("goldCost", d.goldCost);
                d.woodCost        = e.value("woodCost", d.woodCost);
                d.providesSupply  = e.value("providesSupply", d.providesSupply);
                d.isDropOff       = e.value("isDropOff", d.isDropOff);
                d.isMainBuilding  = e.value("isMainBuilding", d.isMainBuilding);
                // produces: list of unit string ids -> UnitType (unknown ids skipped).
                if (e.contains("produces")) {
                    d.produces.clear();
                    for (const auto& uid : e["produces"]) {
                        const auto ut = unitTypeFromId(uid.get<std::string>());
                        if (ut) {
                            d.produces.push_back(*ut);
                        } else {
                            std::cerr << "[DataRegistry] building '" << id << "' produces unknown unit '"
                                      << uid << "', skipped\n";
                            allOk = false;
                        }
                    }
                }
                // requirements: list of building string ids -> BuildingType.
                if (e.contains("requirements")) {
                    d.requirements.clear();
                    for (const auto& bid : e["requirements"]) {
                        const auto bt = buildingTypeFromId(bid.get<std::string>());
                        if (bt) {
                            d.requirements.push_back(*bt);
                        } else {
                            std::cerr << "[DataRegistry] building '" << id << "' requires unknown building '"
                                      << bid << "', skipped\n";
                            allOk = false;
                        }
                    }
                }
                if (!requirePositive("maxHp", id, d.maxHp)) { allOk = false; continue; }
                if (!requirePositive("footprintWidth", id, d.footprintWidth)) { allOk = false; continue; }
                if (!requirePositive("footprintHeight", id, d.footprintHeight)) { allOk = false; continue; }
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
                d.footprintWidth       = e.value("footprintWidth", d.footprintWidth);
                d.footprintHeight      = e.value("footprintHeight", d.footprintHeight);
                if (!requirePositive("initialAmount", id, d.initialAmount)) { allOk = false; continue; }
                if (!requirePositive("footprintWidth", id, d.footprintWidth)) { allOk = false; continue; }
                if (!requirePositive("footprintHeight", id, d.footprintHeight)) { allOk = false; continue; }
                m_resources[tid.index()] = d;
                ++resourceCount;
            }
        } else {
            allOk = false;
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
                  << buildingCount << " buildings, " << resourceCount
                  << " resources, " << spriteCount << " sprites from " << dir
                  << (allOk ? "" : " (with warnings)") << std::endl;
        return allOk;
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

    const BuildingStaticData* DataRegistry::building(const type::TypeId id) const {
        if (!id.valid()) return nullptr;
        const auto it = m_buildings.find(id.index());
        return it == m_buildings.end() ? nullptr : &it->second;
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

    std::optional<model::BuildingType> DataRegistry::buildingEnumFor(const type::TypeId id) const {
        const auto it = m_buildingByTypeId.find(id.index());
        if (it == m_buildingByTypeId.end()) return std::nullopt;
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
        if (const auto tid = type::TypeId::find(id)) {
            if (const auto* d = building(*tid)) return d;
        }
        const auto it = m_buildingIds.find(id);
        return it == m_buildingIds.end() ? nullptr : &building(it->second);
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

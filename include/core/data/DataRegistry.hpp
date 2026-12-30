#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "core/data/AbilityData.hpp"
#include "core/data/BuildingStaticData.hpp"
#include "core/data/RaceStaticData.hpp"
#include "core/data/ResearchData.hpp"
#include "core/data/ResourceStaticData.hpp"
#include "core/data/SpriteData.hpp"
#include "core/data/TerrainData.hpp"
#include "core/data/UnitStaticData.hpp"
#include "core/type/TypeId.hpp"

namespace rts::core::data {
    // Central authority for design-time (static) data. Seeded with the built-in
    // defaults at construction, then optionally overridden by JSON files loaded
    // from a data directory. Lookups by enum (internal id) or string id.
    class DataRegistry {
    public:
        // Process-wide registry. Lazily constructed and seeded with defaults so
        // it is safe to query before any JSON has been loaded.
        static DataRegistry& global();

        // Loads units.json / buildings.json / tech.json / races.json / resources.json / animations.json
        // / terrain.json and strings/ko.json from dir. Missing
        // or malformed files are logged and skipped (seeded defaults stay in
        // place); unknown string ids and out-of-range values are logged and the
        // offending entry is skipped. Returns true only if every file parsed
        // without error. Emits a summary line of how many entries were loaded.
        bool loadFromDirectory(const std::string& dir);

        const UnitStaticData& unit(::rts::UnitType type) const;
        const BuildingStaticData& building(::rts::core::model::BuildingType type) const;
        const ResourceStaticData& resource(ResourceType type) const;

        // ── TypeId 로 찾기 (Phase 1.6b) ──────────────────────────────────
        // enum 오버로드는 참조를 돌려주고 못 찾으면 폴백을 준다. TypeId 판은
        // **포인터를 돌려주고 못 찾으면 nullptr** 이다 — TypeId 는 어떤 문자열로도
        // 만들 수 있으므로 "모르는 타입"이 정상적인 결과이고, 폴백으로 뭉개면
        // 맵의 오타가 워리어로 조용히 둔갑한다.
        const UnitStaticData* unit(type::TypeId id) const;
        // 이미 게임에 있는 유닛이나 생산 대기열처럼 등록된 id 만 들어오는 자리에서 쓴다.
        // 그래도 모르는 id 면 워리어의 데이터다. 밖에서 온 id 는 unit() 으로 확인하십시오.
        const UnitStaticData& unitOrDefault(type::TypeId id) const;
        const BuildingStaticData* building(type::TypeId id) const;
        // unitOrDefault 와 같다. 모르는 id 면 병영의 데이터다.
        const BuildingStaticData& buildingOrDefault(type::TypeId id) const;
        const ResourceStaticData* resource(type::TypeId id) const;

        // enum <-> TypeId 다리. enum 이 사라질 때까지만 존재한다 (Phase 1.6d).
        type::TypeId typeIdFor(::rts::UnitType type) const;
        type::TypeId typeIdFor(::rts::core::model::BuildingType type) const;
        type::TypeId typeIdFor(ResourceType type) const;
        std::optional<::rts::UnitType> unitEnumFor(type::TypeId id) const;
        std::optional<ResourceType> resourceEnumFor(type::TypeId id) const;

        // String id -> typed data; nullptr when the id is unknown.
        const UnitStaticData* unitById(const std::string& id) const;
        const BuildingStaticData* buildingById(const std::string& id) const;
        const ResourceStaticData* resourceById(const std::string& id) const;

        std::vector<type::TypeId> abilityIds() const;  // in the order of their names
        // How soldiers of different kinds help each other bring down one enemy.
        const HuntRule& huntRule() const noexcept { return m_huntRule; }
        const FusionRule& fusionRule() const noexcept { return m_fusionRule; }
        // What comes of two units of these kinds, in either order; null when nothing does.
        const UnitStaticData* fusionOf(type::TypeId a, type::TypeId b) const;
        // The kinds that fusions make, in the order of their names.
        const std::vector<type::TypeId>& fusions() const noexcept { return m_fusions; }
        // Null for an id that names none: a line of research, or one step of it.
        const ResearchLine* researchLine(type::TypeId id) const;
        const ResearchStep* researchStep(type::TypeId id) const;
        std::vector<type::TypeId> researchLineIds() const;  // in the order of their names
        // Null for an id that names none, and so for a unit without one.
        const AbilityData* ability(type::TypeId id) const;
        const RepairRule& repairRule() const noexcept { return m_repairRule; }
        const RemainsRule& remainsRule() const noexcept { return m_remainsRule; }
        // How a building turns a unit into this kind (see AttuneData); null when none does.
        const AttuneData* attunementTo(type::TypeId kind) const;

        // The races as races.json lists them; there is always one. The first is the one that
        // maps are written for and that a player without a choice gets.
        const std::vector<RaceStaticData>& races() const noexcept { return m_races; }
        const RaceStaticData* race(type::TypeId id) const;
        const RaceStaticData& raceOrDefault(type::TypeId id) const;
        // The race whose workers put up this building. Null for one that belongs to none.
        const RaceStaticData* raceBuilding(type::TypeId building) const;
        bool isWorkerOfRace(type::TypeId unit) const;
        // Whether somebody it trains does something with those who fell.
        bool usesRemains(const RaceStaticData& race) const;
        // Whether soldiers it trains wait as pacts until somebody lets them out.
        bool usesPacts(const RaceStaticData& race) const;
        // Whether a building of this kind trains a unit that counts as army.
        bool producesArmy(const BuildingStaticData& building) const;
        // What a unit of this kind costs from nothing: one that is made of another includes it.
        model::Cost fullCost(const UnitStaticData& unit) const;
        // What it costs to make it of the unit it is made of, food included.
        model::Cost conversionCost(const UnitStaticData& unit) const;
        // What a player of the race begins with. Invalid when the race has none.
        type::TypeId mainBuildingOf(const RaceStaticData& race) const;
        type::TypeId workerOf(const RaceStaticData& race) const;

        // ── 열거 (검증 도구용) ──────────────────────────────────────────
        // 등록된 모든 타입을 **id 문자열 오름차순**으로 돌려준다.
        // TypeId::index() 순서로 돌리면 인터닝 순서 = 로드 순서에 따라 달라져
        // 기계마다 보고가 달라진다. 진단 출력은 재현 가능해야 한다.
        std::vector<type::TypeId> unitTypeIds() const;
        std::vector<type::TypeId> buildingTypeIds() const;
        std::vector<type::TypeId> resourceTypeIds() const;

        // Sprite/animation clip by key (e.g. "unit.warrior.blue.move",
        // "building.barracks.red", "resource.gold.3"); nullptr when unknown.
        const SpriteClip* sprite(const std::string& key) const;
        // The kinds of land, never empty. A later one lies over an earlier one where they meet.
        const std::vector<TerrainTheme>& themes() const noexcept { return m_themes; }
        std::optional<std::uint8_t> themeById(const std::string& id) const;  // its place in themes()
        const std::vector<PropData>& props() const noexcept { return m_props; }
        const PropData* propById(const std::string& id) const;  // null for an id that names none
        // Maps a unit string id to its sprite-set name (e.g. "lancer" -> "lancer");
        // returns the id itself when no mapping is defined.
        std::string unitSpriteSet(const std::string& unitId) const;

        // On-screen text by key (e.g. "refusal.gold"), from data/strings. An unknown key
        // comes back as it is, so that a missing text shows on the screen.
        std::string text(const std::string& key) const;

    private:
        DataRegistry();
        void seedDefaults();
        void seedSprites();
        bool loadResearch(const std::string& path);
        bool loadTerrain(const std::string& path);
        // Enlarges the pictures of buildings and resources, and gives every building its own site and ruin.
        bool loadVisualScale(const std::string& path);
        // None for a name that means nothing.
        static AttackLine attackLineFromString(const std::string& name);
        // Fills BuildingStaticData::sendsOnTo of the buildings of every race.
        void linkConversions();
        // Gives every building the repair of its race. False when two races want different ones for it.
        bool linkBuildingRepairs();

        // 정적 데이터는 전부 **TypeId::index() 로** 저장한다. enum 에 없는 id 도
        // 담을 수 있어야 맵/룰셋이 새 타입을 정의할 수 있다 (요구사항 1).
        std::unordered_map<std::uint32_t, UnitStaticData> m_units;
        std::unordered_map<std::uint32_t, BuildingStaticData> m_buildings;
        std::unordered_map<std::uint32_t, ResourceStaticData> m_resources;
        std::vector<RaceStaticData> m_races;
        HuntRule m_huntRule {};
        FusionRule m_fusionRule {};
        RepairRule m_repairRule {};
        RemainsRule m_remainsRule {};
        std::vector<type::TypeId> m_fusions;
        std::unordered_map<std::uint32_t, AbilityData> m_abilities;
        std::unordered_map<std::uint32_t, ResearchLine> m_researchLines;
        std::unordered_map<std::uint32_t, ResearchStep> m_researchSteps;

        // TypeId::index() -> enum. enum 이 저장 키인 동안의 다리다.
        std::unordered_map<std::uint32_t, ::rts::UnitType> m_unitByTypeId;
        std::unordered_map<std::uint32_t, ResourceType> m_resourceByTypeId;
        std::unordered_map<::rts::UnitType, type::TypeId> m_unitTypeIds;
        std::unordered_map<::rts::core::model::BuildingType, type::TypeId> m_buildingTypeIds;
        std::unordered_map<ResourceType, type::TypeId> m_resourceTypeIds;

        std::unordered_map<std::string, ::rts::UnitType> m_unitIds;
        std::unordered_map<std::string, ResourceType> m_resourceIds;

        std::vector<TerrainTheme> m_themes { { .id = "meadow", .name = "meadow",
            .ground = "../../art/terrain/ground.png", .liquid = "../../art/terrain/water.png",
            .shore = "../../art/terrain/grass_block.png", .edges = {} } };
        std::vector<PropData> m_props;
        std::unordered_map<std::string, SpriteClip> m_sprites;
        std::unordered_map<std::string, std::string> m_unitSpriteSets;
        std::unordered_map<std::string, std::string> m_texts;
    };

    // Puts a value where a text of data/strings has the placeholder, such as "{gold}".
    void fillIn(std::string& text, std::string_view placeholder, const std::string& value);
}

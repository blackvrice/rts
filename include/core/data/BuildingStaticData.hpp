#pragma once

#include <optional>
#include <string>
#include <vector>

#include "core/data/BuildingRepairData.hpp"
#include "core/data/ClickBox.hpp"
#include "core/data/CombatTypes.hpp"
#include "core/type/TypeId.hpp"
#include "core/data/TechTree.hpp"
#include "core/data/UnitStaticData.hpp"
#include "core/model/Building.hpp"
#include "core/model/PlayerResourceState.hpp"

namespace rts::core::data {
    // Soldiers of one kind of hunter get HP back near the building while they do not fight.
    struct RestData {
        ::rts::core::type::TypeId huntsAs {};
        float radius { 0.0f };  // world units, from center to center
        RecoveryData recovery {};

        constexpr bool any() const noexcept { return recovery.any(); }
    };

    // Turns a unit of one of these kinds into another one of them. The unit walks there for it.
    struct AttuneData {
        std::vector<::rts::core::type::TypeId> kinds {};
        int manaCost { 0 };
        float seconds { 0.0f };

        ::rts::core::model::Cost cost() const { return { 0, manaCost, 0 }; }
    };

    // Mends units of these kinds, one at a time. It takes the place of one in training.
    struct RestoreData {
        std::vector<::rts::core::type::TypeId> kinds {};
        float perSecond { 0.0f };
        int hpPerGold { 1 };
    };

    // Adds remains to those its player keeps, however many buildings of the kind there are.
    struct RemainsSourceData {
        float seconds { 0.0f };  // for each
        int upTo { 0 };          // it stops while there are that many

        constexpr bool any() const noexcept { return seconds > 0.0f; }
    };

    // Uses up remains its player keeps to train a unit faster, as soon as there are enough.
    struct RemainsHurryData {
        int remains { 0 };
        float share { 0.0f };  // of the training it saves

        constexpr bool any() const noexcept { return remains > 0; }
    };

    // Lets out waiting pacts all at once, on visible ground near it. All gates of a player share the
    // times.
    struct DescentData {
        float reach { 0.0f };         // world units, from its center
        float omenSeconds { 0.0f };   // everybody who sees the place is warned that long
        int food { 0 };               // of all that come at once, at most
        float restSeconds { 0.0f };   // until the next one, once anybody came
        float retrySeconds { 0.0f };  // the same when nobody did, or the gate fell first

        constexpr bool any() const noexcept { return reach > 0.0f; }
    };

    struct BuildingStaticData {
        std::string displayName { "Building" };
        // HUD selection portrait (Tiny Swords-relative path); empty = generic fallback.
        std::string portrait {};
        float maxHp { 800.0f };
        // Footprint measured in grid tiles (square placement region).
        int footprintWidth { 3 };
        int footprintHeight { 3 };
        // Which site and ruin of the race it takes, and how much blows up. 0: as wide as the footprint.
        int sizeClass { 0 };
        int pictureSize() const { return sizeClass > 0 ? sizeClass : footprintWidth; }
        ClickBox clickBox {};
        // Reveal radius authored in map tiles. A non-positive value keeps the
        // legacy footprint-derived vision fallback for old or partial data files.
        float sightRange { 0.0f };
        float buildTimeSeconds { 20.0f };
        int goldCost { 0 };
        int manaCost { 0 };
        // Unit types this building can train; produces.front() is the default.
        std::vector<::rts::core::type::TypeId> produces {};
        // Kinds other buildings of its race make out of what this one trains. It takes orders for
        // them and sends the new unit there. Worked out from the data, not written in it.
        std::vector<::rts::core::type::TypeId> sendsOnTo {};
        // How many units it can work on at the same time: the one in training and those it converts.
        int trainSlots { 1 };
        // In the worker's second page of buildings, for research and the like.
        bool isResearch { false };
        // The letter that chooses it while its page of the build menu is open. Empty: only the button does.
        std::string hotkey {};
        // Population capacity contributed while completed.
        int providesSupply { 0 };
        // Whether workers can return gathered resources here.
        bool isDropOff { false };
        // Goes up only on a node of this resource, and lets the workers of its team work it.
        std::optional<::rts::core::model::ResourceNode::ResourceType> extracts {};
        // 본진 건물인가 — 이걸 모두 잃으면 패배하고, 경기 시작 시 카메라가 여기를
        // 비추고, AI 의 집결·공격 기준점이 된다. "타운홀인가"를 대신한다.
        // docs/13-ROLE-SURVEY.md
        bool isMainBuilding { false };
        RestData rest {};
        // How it gets HP back once it stands. It comes from its race (races.json), never from its own entry.
        BuildingRepairData repair {};
        AttuneData attunes {};
        // A fused spirit within this distance (from center to center) parts in half the time.
        float quickSplitRadius { 0.0f };
        RestoreData restores {};
        // Flying machines this near to its walls can be repaired.
        float dockRadius { 0.0f };
        // When its player wants it to, it sends workers to damaged machines this near to it.
        float autoRepairRadius { 0.0f };
        // Remains are brought here, and those who summon take one along from here.
        bool storesRemains { false };
        RemainsSourceData remainsEvery {};
        RemainsHurryData remainsHurry {};
        float deliversEvery { 0.0f };  // seconds from one waiting pact it lets out to the next
        DescentData descent {};
        // Building types that must exist (completed) before this can be built: one of each group.
        std::vector<AnyBuilding> requirements {};
        // Lines of research that this building can work on (DataRegistry::researchLine), from tech.json.
        std::vector<::rts::core::type::TypeId> research {};
        // Defensive class for weapon/armor effectiveness (buildings are fortified).
        ArmorType armorType { ArmorType::Fortified };

        // 이 데이터의 문자열 id 핸들. DataRegistry 가 시드·로드 시에 채운다.
        // 건물의 종류를 말하는 유일한 값이다 — 데이터에만 있는 건물도 여기로 구별된다.
        ::rts::core::type::TypeId typeId {};

        ::rts::core::model::Cost cost() const {
            return { goldCost, manaCost, 0 };
        }
    };

    inline BuildingStaticData townHallStaticData() {
        return BuildingStaticData {
            .displayName = "Town Hall",
            .portrait = "Buildings/Blue Buildings/Castle.png",
            .maxHp = 1500.0f,
            .footprintWidth = 4,
            .footprintHeight = 4,
            .buildTimeSeconds = 30.0f,
            .goldCost = 400,
            .manaCost = 0,
            .produces = { ::rts::core::type::TypeId::intern("worker") },
            .providesSupply = 20,
            .isDropOff = true,
            .isMainBuilding = true,
            .requirements = {}
        };
    }

    inline BuildingStaticData barracksStaticData() {
        return BuildingStaticData {
            .displayName = "Barracks",
            .portrait = "Buildings/Blue Buildings/Barracks.png",
            .maxHp = 800.0f,
            .footprintWidth = 3,
            .footprintHeight = 3,
            .buildTimeSeconds = 20.0f,
            .goldCost = 150,
            .manaCost = 0,
            .produces = { ::rts::core::type::TypeId::intern("warrior"),
                          ::rts::core::type::TypeId::intern("archer"),
                          ::rts::core::type::TypeId::intern("marine") },
            .providesSupply = 0,
            .isDropOff = false,
            .requirements = { { ::rts::core::type::TypeId::intern("town_hall") } }
        };
    }

    // Built-in fallback table used to seed the DataRegistry and as a safety net
    // when no JSON override exists for a type.
    inline BuildingStaticData defaultBuildingStaticDataFor(const ::rts::core::model::BuildingType type) {
        switch (type) {
            case ::rts::core::model::BuildingType::TownHall:
                return townHallStaticData();
            case ::rts::core::model::BuildingType::Barracks:
                return barracksStaticData();
        }
        return barracksStaticData();
    }

    // Registry-backed lookup (data/buildings.json overrides the defaults).
    // Defined in DataRegistry.cpp.
    BuildingStaticData buildingStaticDataFor(::rts::core::model::BuildingType type);
}

namespace rts::data {
    using ::rts::core::data::BuildingStaticData;
}

#pragma once

#include <cstdint>
#include <memory>
#include <vector>

#include "core/model/Vector2D.hpp"
#include "core/type/TypeId.hpp"

namespace rts::core::model {
    class IGameElement;
}

namespace rts::core::world {
    class GameWorld;

    enum class SoundCue : std::uint8_t {
        Select,
        MoveOrder,
        AttackOrder,
        AttackFire,
        Hit,
        Death,
        ProductionComplete,
        ConstructionComplete,
        ResourceShortage,
        ResourceGather,
        Victory,
        Defeat,
        Explosion,
        UnderAttack
    };

    enum class EffectType : std::uint8_t {
        AttackFlash,
        HitSpark,
        DeathBurst,
        Explosion,
        ConstructionDust,
        ResourceGather,
        ScorchDecal,
        BloodDecal,
        Heal,
        AbilityRing, // as far as an ability reached
        Fusion,      // spirits become one or part
        Raising,     // someone rises from remains
        Reveal,      // a fairy lights an enemy
        Descent,     // demons come through a rift
        Ruin,        // what is left of a building
        Fallen       // a unit that goes down, lies there and sinks into the ground
    };

    struct FeedbackEvent {
        std::uint64_t serial { 0 };
        SoundCue cue { SoundCue::Select };
        model::Vector2D position {};
        float volume { 70.0f };
        int ownerId { 0 };  // this player hears it without a view of the place, 0 = nobody
    };

    // Why the game does not carry out an order. The simulation only names the reason; the
    // UI chooses the words and the sound. Not part of worldHash or of a saved game.
    enum class RefusalReason : std::uint8_t {
        None,
        NotEnoughResources,
        SupplyFull,    // more houses help
        SupplyCapped,  // they do not: the most a player can have
        MissingBuilding,
        ResearchDone,      // nothing is left of that line
        ResearchUnderWay,  // a building works on it, or has it in its queue
        QueueFull,
        UnderConstruction,
        NotTrainedHere,
        BlockedSite,
        SiteOutOfReach,
        NothingToGather,
        NeedsExtractor,  // workers cannot use the resource without a building on it
        NeedsResource,   // the building goes up only on a resource
        NothingToConvert, // no unit of the kind it is made of is free
        NothingToAttune,  // the same for a building that turns one of several kinds into another
        NothingToFuse,    // the two kinds it takes are not both there
        TooFarToFuse,     // or something is between them
        NotReadyToReshape,
        NothingToSplit,
        TooWeakToSplit,   // not enough HP for two
        NoRoomToSplit,
        NothingToRefit,   // like NothingToConvert, for equipment
        NothingToRepair,
        EnoughRepairers,  // as many as can work on that building are at it
        MendRests,        // the button of the building was used a moment ago
        NoRemains,        // none are stored
        EnoughLaborers,   // as many as one player can have at once are there
        RepairStopped,    // the repair of a building under way: the resources ran out
        NeedsDock,        // a flying machine is repaired only beside a dock, and not by workers
        NoPacts,          // nobody waits to be let out through a rift
        TooFarFromGate,
        GateRests,
        GateIsOpen,       // a descent is under way already
        UnseenGround,
        NoRoomToDescend,
        CannotCastNow,       // stunned, or becoming something else
        Silenced,
        AbilityRests,
        NotEnoughMp,
        NoTargetForAbility,  // there is nobody that it could be used on
        UnseenTarget,
        TooFarToCast
    };

    struct OrderRefusal {
        RefusalReason reason { RefusalReason::None };
        int missingGold { 0 };  // both only for NotEnoughResources and RepairStopped
        int missingMana { 0 };
        type::TypeId missingBuilding {};  // only for MissingBuilding
        type::TypeId missingUnit {};      // only for NothingToConvert and NothingToRefit
        int missingMp { 0 };    // only for NotEnoughMp
        int waitSeconds { 0 };  // only for AbilityRests and MendRests
        int most { 0 };         // only for EnoughLaborers

        bool refused() const noexcept { return reason != RefusalReason::None; }
    };

    struct RefusalEvent {
        std::uint64_t serial { 0 };
        int playerId { 0 };  // whose order it was
        OrderRefusal refusal {};
    };

    // How a save or a load went, for the player who asked for it.
    enum class SaveNotice : std::uint8_t {
        Saved,
        NotSaved,
        Loaded,
        NotLoaded,
        OtherVersion,
        NothingToLoad
    };

    struct SaveEvent {
        std::uint64_t serial { 0 };
        SaveNotice notice { SaveNotice::Saved };
    };

    // Something of a player's lost health to an enemy. One for every hit: which of them the
    // player has to hear about is up to the UI.
    struct AttackEvent {
        std::uint64_t serial { 0 };
        int playerId { 0 };  // whose it was
        bool building { false };
        model::Vector2D position {};
    };

    struct ActiveEffect {
        EffectType type { EffectType::HitSpark };
        model::Vector2D position {};
        float radius { 32.0f };
        float age { 0.0f };  // below zero: it has not begun yet
        float duration { 0.45f };
        float rotation { 0.0f };
        std::uint32_t color { 0xFFFFFFFFu };  // 0xRRGGBBAA
        int ownerId { 0 };  // this player sees it without a view of the place, 0 = nobody
        type::TypeId kind {};  // for Ruin and Fallen: the building or unit it was
        bool facesLeft { false }, falls { false };  // only for Fallen; falls: from the air
    };

    void resetRuntimeServices(const GameWorld& world);
    void updateRuntimeServices(GameWorld& world, float dt);

    void emitSound(GameWorld& world, SoundCue cue,
                   model::Vector2D position = {}, float volume = 70.0f, int ownerId = 0);
    void emitRefusal(GameWorld& world, int playerId, const OrderRefusal& refusal);
    void emitSaveNotice(GameWorld& world, SaveNotice notice);
    void emitAttack(GameWorld& world, int playerId, bool building, model::Vector2D position);
    void emitEffect(GameWorld& world, EffectType type,
                    model::Vector2D position, float radius,
                    float duration, std::uint32_t color = 0xFFFFFFFFu,
                    float rotation = 0.0f);
    void emitEffect(GameWorld& world, const ActiveEffect& effect);

    // Serials keep rising over a restart or a load, so a reader can skip what it has seen.
    const std::vector<FeedbackEvent>& feedbackEvents(const GameWorld& world);
    const std::vector<RefusalEvent>& refusalEvents(const GameWorld& world);
    const std::vector<SaveEvent>& saveEvents(const GameWorld& world);
    const std::vector<AttackEvent>& attackEvents(const GameWorld& world);
    const std::vector<ActiveEffect>& activeEffects(const GameWorld& world);

    void rebuildSpatialIndex(const GameWorld& world);
    std::vector<std::shared_ptr<model::IGameElement>> queryRadius(
        const GameWorld& world, model::Vector2D center, float radius);

    const char* soundCueKey(SoundCue cue);
}

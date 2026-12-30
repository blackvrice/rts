#include "game/game/OrderNotice.hpp"

#include "core/data/DataRegistry.hpp"
#include "game/game/CommandTooltip.hpp"

namespace rts::core::manager {
    namespace {
        const char* shortageKey(const world::OrderRefusal& refusal) {
            return refusal.missingMana <= 0 ? "refusal.gold"
                 : refusal.missingGold <= 0 ? "refusal.mana" : "refusal.gold_and_mana";
        }

        const char* textKey(const world::OrderRefusal& refusal) {
            using Reason = world::RefusalReason;
            switch (refusal.reason) {
                case Reason::None:              break;
                case Reason::NotEnoughResources: return shortageKey(refusal);
                case Reason::SupplyFull:        return "refusal.supply_full";
                case Reason::SupplyCapped:      return "refusal.supply_capped";
                case Reason::MissingBuilding:   return "refusal.missing_building";
                case Reason::ResearchDone:      return "refusal.research_done";
                case Reason::ResearchUnderWay:  return "refusal.research_under_way";
                case Reason::QueueFull:         return "refusal.queue_full";
                case Reason::UnderConstruction: return "refusal.under_construction";
                case Reason::NotTrainedHere:    return "refusal.not_trained_here";
                case Reason::BlockedSite:       return "refusal.blocked_site";
                case Reason::SiteOutOfReach:    return "refusal.site_out_of_reach";
                case Reason::NothingToGather:   return "refusal.nothing_to_gather";
                case Reason::NeedsExtractor:    return "refusal.needs_extractor";
                case Reason::NeedsResource:     return "refusal.needs_resource";
                case Reason::NothingToConvert:  return "refusal.nothing_to_convert";
                case Reason::NothingToAttune:   return "refusal.nothing_to_attune";
                case Reason::NothingToFuse:     return "refusal.nothing_to_fuse";
                case Reason::TooFarToFuse:      return "refusal.too_far_to_fuse";
                case Reason::NotReadyToReshape: return "refusal.not_ready_to_reshape";
                case Reason::NothingToSplit:    return "refusal.nothing_to_split";
                case Reason::TooWeakToSplit:    return "refusal.too_weak_to_split";
                case Reason::NoRoomToSplit:     return "refusal.no_room_to_split";
                case Reason::NothingToRefit:    return "refusal.nothing_to_refit";
                case Reason::NothingToRepair:   return "refusal.nothing_to_repair";
                case Reason::EnoughRepairers:   return "refusal.enough_repairers";
                case Reason::MendRests:         return "refusal.mend_rests";
                case Reason::NoRemains:         return "refusal.no_remains";
                case Reason::EnoughLaborers:    return "refusal.enough_laborers";
                case Reason::RepairStopped:     return "refusal.repair_stopped";
                case Reason::NeedsDock:         return "refusal.needs_dock";
                case Reason::NoPacts:           return "refusal.no_pacts";
                case Reason::TooFarFromGate:    return "refusal.too_far_from_gate";
                case Reason::GateRests:         return "refusal.gate_rests";
                case Reason::GateIsOpen:        return "refusal.gate_is_open";
                case Reason::UnseenGround:      return "refusal.unseen_ground";
                case Reason::NoRoomToDescend:   return "refusal.no_room_to_descend";
                case Reason::CannotCastNow:     return "refusal.cannot_cast_now";
                case Reason::Silenced:          return "refusal.silenced";
                case Reason::AbilityRests:      return "refusal.ability_rests";
                case Reason::NotEnoughMp:       return "refusal.not_enough_mp";
                case Reason::NoTargetForAbility: return "refusal.no_target_for_ability";
                case Reason::UnseenTarget:      return "refusal.unseen_target";
                case Reason::TooFarToCast:      return "refusal.too_far_to_cast";
            }
            return "";
        }
    }

    std::string refusalText(const world::OrderRefusal& refusal) {
        if (!refusal.refused()) {
            return {};
        }
        const auto& registry = data::DataRegistry::global();
        std::string text = registry.text(textKey(refusal));
        data::fillIn(text, "{shortage}", registry.text(shortageKey(refusal)));  // has the amounts to fill in
        data::fillIn(text, "{gold}", std::to_string(refusal.missingGold));
        data::fillIn(text, "{mana}", std::to_string(refusal.missingMana));
        data::fillIn(text, "{mp}", std::to_string(refusal.missingMp));
        data::fillIn(text, "{seconds}", std::to_string(refusal.waitSeconds));
        data::fillIn(text, "{count}", std::to_string(refusal.most));
        if (registry.building(refusal.missingBuilding)) data::fillIn(text, "{building}", buildingName(refusal.missingBuilding));
        if (registry.unit(refusal.missingUnit)) data::fillIn(text, "{unit}", unitName(refusal.missingUnit));
        return text;
    }

    std::string saveText(const world::SaveNotice notice) {
        const char* key = "";
        switch (notice) {
            case world::SaveNotice::Saved:         key = "save.saved"; break;
            case world::SaveNotice::NotSaved:      key = "save.not_saved"; break;
            case world::SaveNotice::Loaded:        key = "save.loaded"; break;
            case world::SaveNotice::NotLoaded:     key = "save.not_loaded"; break;
            case world::SaveNotice::OtherVersion:  key = "save.other_version"; break;
            case world::SaveNotice::NothingToLoad: key = "save.nothing_to_load"; break;
        }
        return data::DataRegistry::global().text(key);
    }
}

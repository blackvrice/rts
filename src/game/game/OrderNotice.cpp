#include "game/game/OrderNotice.hpp"

#include <string_view>

#include "core/data/DataRegistry.hpp"
#include "core/model/Building.hpp"

namespace rts::core::manager {
    namespace {
        const char* shortageKey(const world::OrderRefusal& refusal) {
            return refusal.missingWood <= 0 ? "refusal.gold"
                 : refusal.missingGold <= 0 ? "refusal.wood" : "refusal.gold_and_wood";
        }

        const char* textKey(const world::OrderRefusal& refusal) {
            using Reason = world::RefusalReason;
            switch (refusal.reason) {
                case Reason::None:              break;
                case Reason::NotEnoughResources: return shortageKey(refusal);
                case Reason::SupplyFull:        return "refusal.supply_full";
                case Reason::MissingBuilding:   return "refusal.missing_building";
                case Reason::MissingUpgrade:    return "refusal.missing_upgrade";
                case Reason::QueueFull:         return "refusal.queue_full";
                case Reason::UnderConstruction: return "refusal.under_construction";
                case Reason::NotTrainedHere:    return "refusal.not_trained_here";
                case Reason::BlockedSite:       return "refusal.blocked_site";
                case Reason::SiteOutOfReach:    return "refusal.site_out_of_reach";
                case Reason::NothingToGather:   return "refusal.nothing_to_gather";
                case Reason::NothingToRepair:   return "refusal.nothing_to_repair";
                case Reason::RepairStopped:     return "refusal.repair_stopped";
            }
            return "";
        }

        void fill(std::string& text, const std::string_view placeholder, const std::string& value) {
            if (const auto at = text.find(placeholder); at != std::string::npos) {
                text.replace(at, placeholder.size(), value);
            }
        }
    }

    std::string refusalText(const world::OrderRefusal& refusal) {
        if (!refusal.refused()) {
            return {};
        }
        const auto& registry = data::DataRegistry::global();
        std::string text = registry.text(textKey(refusal));
        fill(text, "{shortage}", registry.text(shortageKey(refusal)));  // has the amounts to fill in
        fill(text, "{gold}", std::to_string(refusal.missingGold));
        fill(text, "{wood}", std::to_string(refusal.missingWood));
        const auto building = registry.typeIdFor(refusal.missingBuilding);
        fill(text, "{building}", registry.text("building." + std::string(building.str())));
        return text;
    }

    std::string saveText(const world::SaveNotice notice) {
        const char* key = "";
        switch (notice) {
            case world::SaveNotice::Saved:         key = "save.saved"; break;
            case world::SaveNotice::NotSaved:      key = "save.not_saved"; break;
            case world::SaveNotice::Loaded:        key = "save.loaded"; break;
            case world::SaveNotice::NotLoaded:     key = "save.not_loaded"; break;
            case world::SaveNotice::NothingToLoad: key = "save.nothing_to_load"; break;
        }
        return data::DataRegistry::global().text(key);
    }
}

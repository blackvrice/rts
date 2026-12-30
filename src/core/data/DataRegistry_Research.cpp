// DataRegistry: data/tech.json, what can be researched.
#include <algorithm>
#include <cmath>
#include <fstream>
#include <iostream>
#include <string>

#include <nlohmann/json.hpp>

#include "core/data/DataRegistry.hpp"

namespace rts::core::data {
    namespace {
        using nlohmann::json;

        std::optional<AttackLine> namedAttackLine(const std::string& name) {
            if (name == "melee") return AttackLine::Melee;
            if (name == "ranged") return AttackLine::Ranged;
            if (name == "air") return AttackLine::Air;
            return std::nullopt;
        }

        AbilityChange changeFrom(const json& c) {
            return { .mpCost = c.value("mpCost", 0), .reach = c.value("reach", 0.0f), .radius = c.value("radius", 0.0f),
                     .seconds = c.value("seconds", 0.0f), .windupSeconds = c.value("windupSeconds", 0.0f),
                     .shield = c.value("shield", 0.0f), .idleSeconds = c.value("idleSeconds", 0.0f) };
        }
    }

    AttackLine DataRegistry::attackLineFromString(const std::string& name) {
        return namedAttackLine(name).value_or(AttackLine::None);
    }

    bool DataRegistry::loadResearch(const std::string& path) {
        json doc;
        try {
            std::ifstream in(path);
            if (!in) {
                std::cerr << "[DataRegistry] cannot open " << path << " (keeping the research there is)\n";
                return false;
            }
            in >> doc;
        } catch (const std::exception& e) {
            std::cerr << "[DataRegistry] parse error in " << path << ": " << e.what() << '\n';
            return false;
        }

        // The file is all there is: what it does not name cannot be researched.
        m_researchLines.clear();
        m_researchSteps.clear();
        for (auto& [index, building] : m_buildings) building.research.clear();

        bool allOk = true;
        const auto levels = doc.value("levels", json::object());
        for (const auto& e : doc.value("research", json::array())) {
            const auto id = e.value("id", std::string {});
            const auto wrong = [&](const std::string& what) {
                std::cerr << "[DataRegistry] research '" << id << "' " << what << ", skipped\n";
                allOk = false;
            };
            ResearchLine line;
            line.typeId = type::TypeId::intern(id);
            if (id.empty() || unit(line.typeId) || m_researchLines.contains(line.typeId.index())) {
                wrong("has no name of its own");
                continue;
            }
            const auto attack = e.value("attackLine", std::string {});
            const auto layer = e.value("defends", std::string {});
            if ((!attack.empty() && !namedAttackLine(attack)) || (!layer.empty() && layer != "ground" && layer != "air")) {
                wrong("names an unknown attack line or layer");
                continue;
            }
            line.attackLine = attackLineFromString(attack);
            line.damagePercent = e.value("damagePercent", 0);
            if (!layer.empty()) line.defends = layer == "air" ? MovementDomain::Air : MovementDomain::Ground;
            line.takenPercent = e.value("takenPercent", 0);
            line.speedPercent = e.value("speedPercent", 0);
            line.mp = e.value("mp", 0);
            line.change = changeFrom(e.value("change", json::object()));
            for (const auto& name : e.value("units", json::array())) {
                const auto* kind = unitById(name.get<std::string>());
                if (kind) line.units.push_back(kind->typeId);
                else wrong("names an unknown unit");
            }
            if (const auto name = e.value("ability", std::string {}); !name.empty()) {
                line.ability = type::TypeId::intern(name);
                if (!ability(line.ability)) {
                    wrong("names an unknown ability");
                    continue;
                }
            }
            // Those who get something from it: with abilities, the units that cast them.
            line.neededUnits = line.units;
            if (line.ability.valid() || line.mp != 0) {
                for (const auto kind : unitTypeIds()) {
                    const auto own = unitOrDefault(kind).ability;
                    if (own.valid() && (line.mp != 0 || own == line.ability)) line.neededUnits.push_back(kind);
                }
            }

            const auto costs = levels.value(e.value("levels", std::string {}), json::array());
            std::vector<ResearchStep> steps;
            for (const auto& cost : costs) {
                const int level = static_cast<int>(steps.size()) + 1;
                steps.push_back({ .typeId = type::TypeId::intern(id + "." + std::to_string(level)), .line = line.typeId,
                                  .level = level, .cost = { cost.value("gold", 0), cost.value("mana", 0), 0 },
                                  .seconds = cost.value("seconds", 0.0f) });
                line.steps.push_back(steps.back().typeId);
            }
            if (steps.empty() || std::ranges::any_of(steps, [](const auto& step) { return step.seconds <= 0.0f; })) {
                wrong("has no levels, or one that takes no time");
                continue;
            }
            std::vector<BuildingStaticData*> places;
            for (const auto& name : e.value("at", json::array())) {
                const auto at = m_buildings.find(type::TypeId::intern(name.get<std::string>()).index());
                if (at == m_buildings.end()) wrong("names an unknown building");
                else places.push_back(&at->second);
            }
            for (auto* place : places) place->research.push_back(line.typeId);
            for (const auto& step : steps) m_researchSteps[step.typeId.index()] = step;
            m_researchLines[line.typeId.index()] = std::move(line);
        }
        return allOk;
    }

    const ResearchLine* DataRegistry::researchLine(const type::TypeId id) const {
        const auto found = m_researchLines.find(id.index());
        return id.valid() && found != m_researchLines.end() ? &found->second : nullptr;
    }

    const ResearchStep* DataRegistry::researchStep(const type::TypeId id) const {
        const auto found = m_researchSteps.find(id.index());
        return id.valid() && found != m_researchSteps.end() ? &found->second : nullptr;
    }

    std::vector<type::TypeId> DataRegistry::researchLineIds() const {
        std::vector<type::TypeId> ids;
        for (const auto& [index, line] : m_researchLines) ids.push_back(line.typeId);
        std::ranges::sort(ids, {}, [](const auto id) { return id.str(); });
        return ids;
    }
}

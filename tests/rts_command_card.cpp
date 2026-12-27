// tests/rts_command_card.cpp
//
// What the command card says about its buttons: the window over it names the price, the time, the
// buildings it takes and the key, and marks what the player lacks.

#include <algorithm>
#include <filesystem>
#include <iostream>
#include <memory>
#include <string>
#include <variant>
#include <vector>

#include "core/command/CommandRouterBase.hpp"
#include "core/command/LogicCommandBus.hpp"
#include "core/command/UICommand.hpp"
#include "core/data/DataPaths.hpp"
#include "core/data/DataRegistry.hpp"
#include "core/manager/CameraManager.hpp"
#include "core/model/Building.hpp"
#include "core/model/PlayerSlot.hpp"
#include "core/model/Unit.hpp"
#include "core/render/RenderCommand.hpp"
#include "core/render/RenderQueue.hpp"
#include "core/world/GameWorld.hpp"
#include "game/game/CommandTooltip.hpp"
#include "game/game/GameUIManager.hpp"
#include "sim/SimHarness.hpp"

namespace {
    using rts::core::model::Building;
    using rts::core::model::BuildingType;
    using rts::core::render::HudTooltip;
    using rts::test::SimHarness;
    namespace TeamId = rts::core::model::TeamId;
    namespace command = rts::core::command;
    namespace render = rts::core::render;

    int g_failures = 0;

    void expect(const bool condition, const std::string& message) {
        if (!condition) {
            std::cerr << "[rts_command_card] FAIL: " << message << '\n';
            ++g_failures;
        }
    }

    // "75 1! 8초": the items in their order, those in red with a mark.
    std::string shown(const std::vector<HudTooltip::Item>& items) {
        std::string text;
        for (const auto& item : items) {
            text += (text.empty() ? "" : " | ") + item.text + (item.missing ? "!" : "");
        }
        return text;
    }

    void expectShown(const std::string& got, const std::string& wanted, const std::string& what) {
        expect(got == wanted, what + ": \"" + got + "\" instead of \"" + wanted + "\"");
    }

    // sim_economy, where the player has a town hall and a worker, with a barracks on top of that.
    class Card {
    public:
        Card() : sim((std::filesystem::path(RTS_TEST_DATA_DIR) / "maps/sim_economy.json").string()),
                 m_ui(m_router, m_bus, m_queue, sim.world(), m_camera) {
            const auto lock = sim.world().acquireWriteLock();
            hall = sim.buildings(TeamId::Player, BuildingType::TownHall).front();
            worker = sim.units(TeamId::Player, rts::UnitType::Worker).front();
            barracks = std::make_shared<Building>(BuildingType::Barracks,
                                                  rts::core::model::Vector2D { 900.0f, 900.0f }, TeamId::Player);
            sim.world().addElement(barracks);
        }

        void have(const int gold, const int wood, const int freeSupply = 5) {
            const auto lock = sim.world().acquireWriteLock();
            auto resources = sim.world().playerResources(TeamId::Player);
            resources.gold = gold;
            resources.wood = wood;
            resources.foodCapacity = 20;
            resources.foodUsed = 20 - freeSupply;
            sim.world().setPlayerResources(TeamId::Player, resources);
        }

        render::UpdateHudSelection selected(const rts::core::model::IGameElement& element) {
            sim.select(element.entityId());
            const auto lock = sim.world().acquireReadLock();
            m_ui.syncWithWorld();
            m_ui.render();
            render::UpdateHudSelection selection;
            for (const auto& item : m_queue.commands()) {
                if (const auto* update = std::get_if<render::UpdateHudSelection>(&item.data)) selection = *update;
            }
            checkThatRedMeansLocked(selection);
            return selection;
        }
        render::HudTrainOption train(const std::size_t index) { return selected(*barracks).trainOptions.at(index); }
        render::HudBuildOption build(const std::size_t index) { return selected(*worker).buildOptions.at(index); }

        void choose(const BuildingType type) {
            m_router.dispatch(command::BuildMenuSelectCommand(static_cast<int>(type)));
        }

        SimHarness sim;
        std::shared_ptr<Building> hall, barracks;
        std::shared_ptr<rts::core::model::Unit> worker;

    private:
        // Whatever locks a button is to be seen in its window, and nothing is red without reason.
        static void checkThatRedMeansLocked(const render::UpdateHudSelection& selection) {
            const auto check = [](const auto& options) {
                for (const auto& option : options) {
                    const auto isMissing = [](const HudTooltip::Item& item) { return item.missing; };
                    const bool red = std::ranges::any_of(option.tooltip.costs, isMissing) ||
                                     std::ranges::any_of(option.tooltip.lines, isMissing);
                    expect(red == option.locked, option.label + (red ? " is not locked but has a red item"
                                                                     : " is locked without a red item"));
                }
            };
            check(selection.trainOptions);
            check(selection.buildOptions);
        }

        command::LogicCommandBus m_bus;
        command::UICommandRouter m_router;
        render::RenderQueue m_queue;
        rts::core::manager::CameraManager m_camera;
        rts::core::manager::GameUIManager m_ui;
    };

    // Runs before the game data is loaded, while there are no texts yet.
    void testTypesWithoutAName() {
        const rts::core::world::GameWorld world;
        const Building barracks(BuildingType::Barracks, {}, TeamId::Player);
        expectShown(rts::core::manager::trainTooltip(world, barracks, rts::UnitType::Warrior, {}).title, "Warrior",
                    "a unit without a name in the texts");
        expectShown(rts::core::manager::buildTooltip(world, TeamId::Player, BuildingType::TownHall, {}).title,
                    "Town Hall", "a building without a name in the texts");
    }

    void testTraining() {
        Card card;
        card.have(75, 35, 1);
        const auto warrior = card.train(0).tooltip, archer = card.train(1).tooltip, marine = card.train(2).tooltip;
        expectShown(warrior.title + ", " + archer.title + ", " + marine.title, "전사, 궁수, 해병", "the names");
        expectShown(shown(warrior.costs), "75 | 1 | 8초", "a warrior for exactly what the player has");
        expectShown(shown(archer.costs), "60 | 35 | 1 | 9초", "an archer for exactly what the player has");
        expect(warrior.lines.empty() && archer.lines.empty(), "nothing else to say about a unit that can be trained");
        expectShown(warrior.hotkey + "," + archer.hotkey + "," + marine.hotkey, "T,,", "the key trains the first unit");
        const auto& icons = archer.costs;
        expect(icons.size() == 4 && icons[0].iconKey == "resource.gold.6" && icons[1].iconKey == "resource.wood" &&
                   icons[2].iconKey == "resource.meat" && icons[3].iconKey.empty(),
               "every price has the picture of its resource");

        card.have(74, 34, 1);
        expectShown(shown(card.train(0).tooltip.costs), "75! | 1 | 8초", "too little gold");
        expectShown(shown(card.train(0).tooltip.lines), "금이 1 부족합니다!", "too little gold");
        expectShown(shown(card.train(1).tooltip.costs), "60 | 35! | 1 | 9초", "too little wood");
        expectShown(shown(card.train(1).tooltip.lines), "목재가 1 부족합니다!", "too little wood");

        card.have(500, 500, 0);
        expectShown(shown(card.train(0).tooltip.costs), "75 | 1! | 8초", "no room for more units");
        expectShown(shown(card.train(0).tooltip.lines), "인구가 가득 찼습니다. 본진이 더 필요합니다!", "no room for more units");
        card.have(0, 0, 0);
        expectShown(shown(card.train(1).tooltip.costs), "60! | 35! | 1! | 9초", "all of it missing");
    }

    // What the price does not show.
    void testBuildingsThatCannotTrain() {
        Card card;
        card.have(5000, 5000);
        for (int i = 0; i < Building::kMaxTrainQueue; ++i) card.barracks->trainUnit(rts::UnitType::Warrior);
        const auto queued = card.train(0);
        expectShown(shown(queued.tooltip.costs), "75 | 1 | 8초", "a full queue");
        expectShown(shown(queued.tooltip.lines), "생산 대기열이 가득 찼습니다!", "a full queue");

        Card site;
        site.have(5000, 5000);
        site.barracks->beginConstruction(20.0f, 80.0f);
        expectShown(shown(site.train(0).tooltip.lines), "아직 짓고 있는 건물입니다!", "a building site");
    }

    void testBuildings() {
        Card card;
        card.have(150, 0, 0);
        const auto hall = card.build(0).tooltip, barracks = card.build(1).tooltip;
        expectShown(hall.title + ", " + barracks.title, "본진, 병영", "the names");
        expectShown(shown(hall.costs), "400! | 30초", "a hall that is too expensive");
        expectShown(shown(hall.lines), "금이 250 부족합니다!", "a hall that is too expensive");
        expectShown(shown(barracks.costs), "150 | 20초", "a barracks for exactly what the player has");
        expectShown(shown(barracks.lines), "필요 건물: 본진", "a barracks next to its hall");

        // The key arms the building that was chosen last.
        expectShown(hall.hotkey + "," + barracks.hotkey, ",B", "the key before anything was chosen");
        card.have(5000, 0);
        card.choose(BuildingType::TownHall);
        expectShown(card.build(0).tooltip.hotkey + "," + card.build(1).tooltip.hotkey, "B,", "the key after a hall");

        // An unfinished hall does not count. It is said once, and the price still shows.
        card.have(100, 0);
        card.hall->beginConstruction(30.0f, 150.0f);
        const auto locked = card.build(1).tooltip;
        expectShown(shown(locked.lines), "필요 건물: 본진!", "a barracks without a hall");
        expectShown(shown(locked.costs), "150! | 20초", "a barracks without a hall");
    }
}

int main() {
    testTypesWithoutAName();
    if (!rts::core::data::DataRegistry::global().loadFromDirectory(rts::core::data::DataRoot)) {
        std::cerr << "[rts_command_card] FAIL: the game data does not load\n";
        return 1;
    }
    testTraining();
    testBuildingsThatCannotTrain();
    testBuildings();

    if (g_failures != 0) {
        std::cerr << "[rts_command_card] " << g_failures << " check(s) failed\n";
        return 1;
    }
    std::cout << "[rts_command_card] all checks passed\n";
    return 0;
}

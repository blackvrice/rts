// tests/rts_command_card.cpp
//
// What the command card says about its buttons: the window over it names the price, the time, the
// buildings it takes and the key, and marks what the player lacks. With several selected, the
// orders go to the one that the card and the colour of a new site are about.

#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <memory>
#include <string>
#include <utility>
#include <variant>
#include <vector>

#include "core/command/CommandRouterBase.hpp"
#include "core/command/LogicCommand.hpp"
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
#include "core/world/WorldRuntimeServices.hpp"
#include "game/game/CommandTooltip.hpp"
#include "game/game/GameUIManager.hpp"
#include "sim/SimHarness.hpp"

namespace {
    using rts::core::model::Building;
    using rts::core::model::BuildingType;
    using rts::core::model::Unit;
    using rts::core::model::Vector2D;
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
            barracks = std::make_shared<Building>(BuildingType::Barracks, Vector2D { 900.0f, 900.0f },
                                                  TeamId::Player);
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
            return hud();
        }
        // The second one with Shift.
        void selectBoth(const rts::core::model::IGameElement& first, const rts::core::model::IGameElement& second) {
            sim.select(first.entityId());
            sim.send(command::SelectCommand(second.getPosition(), second.getPosition(), true));
        }

        render::UpdateHudSelection hud() {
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
        // Whether the site under the mouse is shown as free. Needs a building that was chosen.
        bool showsFreeSite(const Vector2D& at) {
            m_router.dispatch(command::MouseMoveCommand(at - m_camera.position()));
            hud();
            for (const auto& item : m_queue.commands()) {
                const auto* rect = std::get_if<render::DrawRect>(&item.data);
                if (rect && item.zOrder == 50) return rect->border_color == 0x44EE44FFu;
            }
            expect(false, "a chosen building shows its site");
            return false;
        }

        SimHarness sim;
        std::shared_ptr<Building> hall, barracks;
        std::shared_ptr<Unit> worker;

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

    // Trains the first unit on the card, once by its button and once by the key, and takes one back.
    // Each time the queue on the card has to follow, and `other` must not notice.
    void expectCardWorks(Card& card, const Building& other, const std::string& unit, const std::string& what) {
        const auto before = card.hud();
        expect(before.selectedCount == 2 && before.takesOrders, what + ": two are selected");
        expect(!before.trainOptions.empty() && before.trainOptions[0].tooltip.title == unit &&
                   !before.trainOptions[0].locked, what + ": the card offers the unit \"" + unit + "\"");
        if (before.trainOptions.empty()) return;

        const int type = before.trainOptions[0].unitTypeId;
        card.sim.send(command::TrainUnitCommand(-1, type));
        const auto byButton = card.hud();
        expect(byButton.trainQueueCount == 1 && byButton.trainQueue[0].unitTypeId == type,
               what + ": the button trains what it says");
        card.sim.send(command::TrainUnitCommand(-1, -1));
        const auto byKey = card.hud();
        expect(byKey.trainQueueCount == 2 && byKey.trainQueue[1].unitTypeId == type, what + ": and so does the key");
        card.sim.send(command::CancelProductionCommand(-1));
        expect(card.hud().trainQueueCount == 1, what + ": cancelling takes the last one back");
        expect(other.trainQueueSize() == 0, what + ": the other building trains nothing");
        expect(rts::core::world::refusalEvents(card.sim.world()).empty(), what + ": nothing is refused");
    }

    void testSeveralBuildings() {
        for (const bool hallFirst : { true, false }) {
            Card card;
            card.have(5000, 5000);
            if (hallFirst) card.selectBoth(*card.hall, *card.barracks);
            else card.selectBoth(*card.barracks, *card.hall);
            expectCardWorks(card, *card.barracks, "일꾼", hallFirst ? "hall, then barracks" : "barracks, then hall");
        }
        {
            // Older than the barracks, but not the player's.
            Card card;
            card.have(5000, 5000);
            const auto enemyHall = card.sim.buildings(TeamId::Enemy, BuildingType::TownHall).front();
            card.selectBoth(*enemyHall, *card.barracks);
            expectCardWorks(card, *enemyHall, "전사", "an enemy hall with a barracks");
        }
        {
            Card card;
            card.have(5000, 5000);
            card.selectBoth(*card.hall, *card.barracks);
            card.hall->takeDamage(card.hall->getMaxHp() * 2.0f, nullptr);
            card.sim.send(command::TrainUnitCommand(-1, -1));
            expect(card.barracks->trainQueueSize() == 1, "a fallen hall leaves the order to the barracks");
        }
        {
            Card card;
            card.have(5000, 5000);
            card.selected(*card.barracks);
            card.sim.send(command::TrainUnitCommand(-1, -1));
            expect(card.barracks->trainQueueSize() == 1 && card.hall->trainQueueSize() == 0,
                   "a building that is not selected takes no orders");
        }
    }

    // Two workers, one of them on an island. The site is free for the one that would go there, so
    // its colour and the answer to the order are the same, whoever was picked first.
    void testSeveralWorkers() {
        for (const bool olderIsStuck : { true, false }) {
            for (const bool olderFirst : { true, false }) {
                const std::string what = std::string(olderIsStuck ? "older" : "younger") + " worker on the island, " +
                                         (olderFirst ? "older" : "younger") + " one picked first";
                Card card;
                card.have(5000, 5000);
                const auto younger = std::make_shared<Unit>(rts::UnitType::Worker);
                {
                    const auto lock = card.sim.world().acquireWriteLock();
                    const Vector2D island { 1200.0f, 1200.0f }, shore { 1200.0f, 600.0f };
                    card.worker->setPosition(olderIsStuck ? island : shore);
                    younger->setPosition(olderIsStuck ? shore : island);
                    younger->setTeamId(TeamId::Player);
                    card.sim.world().addElement(younger);
                    const auto cell = card.sim.world().gridTransform().worldToGrid(island);
                    std::vector<rts::core::path::GridPos> water;
                    for (int dy = -3; dy <= 3; ++dy) {
                        for (int dx = -3; dx <= 3; ++dx) {
                            if (std::max(std::abs(dx), std::abs(dy)) == 3) water.push_back({ cell.x + dx, cell.y + dy });
                        }
                    }
                    card.sim.world().blockTiles(water);
                }
                if (olderFirst) card.selectBoth(*card.worker, *younger);
                else card.selectBoth(*younger, *card.worker);
                expect(card.hud().selectedCount == 2, what + ": two are selected");

                const Vector2D site { 640.0f, 640.0f };
                card.choose(BuildingType::Barracks);
                expect(card.showsFreeSite(site) == !olderIsStuck, what + ": the site has the wrong colour");
                card.sim.send(command::BuildCommand(static_cast<int>(BuildingType::Barracks), site));
                const auto& refusals = rts::core::world::refusalEvents(card.sim.world());
                const auto wasSent = [](const Unit& unit) { return isValid(unit.buildTargetId()); };
                expect(wasSent(*card.worker) == !olderIsStuck && !wasSent(*younger),
                       what + ": the wrong worker went");
                expect(refusals.size() == (olderIsStuck ? 1u : 0u), what + ": the order gets another answer");
            }
        }
        {
            // Older than the worker that stands next to it.
            Card card;
            card.have(5000, 5000);
            const auto builder = std::make_shared<Unit>(rts::UnitType::Worker);
            const auto warrior = std::make_shared<Unit>(rts::UnitType::Warrior);
            {
                const auto lock = card.sim.world().acquireWriteLock();
                warrior->setPosition({ 1200.0f, 600.0f });
                builder->setPosition({ 1300.0f, 600.0f });
                for (const auto& unit : { warrior, builder }) {
                    unit->setTeamId(TeamId::Player);
                    card.sim.world().addElement(unit);
                }
            }
            card.selectBoth(*warrior, *builder);
            card.sim.send(command::BuildCommand(static_cast<int>(BuildingType::Barracks), Vector2D { 640.0f, 640.0f }));
            expect(isValid(builder->buildTargetId()) && !isValid(card.worker->buildTargetId()),
                   "a warrior leaves the building to the worker picked with it");
        }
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
    testSeveralBuildings();
    testSeveralWorkers();

    if (g_failures != 0) {
        std::cerr << "[rts_command_card] " << g_failures << " check(s) failed\n";
        return 1;
    }
    std::cout << "[rts_command_card] all checks passed\n";
    return 0;
}

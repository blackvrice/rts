// tests/rts_command_card.cpp
//
// What the command card says about its buttons: the window over it names the price, the time, the
// buildings it takes and the key, and marks what the player lacks. With several selected, the
// orders go to the one that the card and the colour of a new site are about.

#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <memory>
#include <mutex>
#include <regex>
#include <set>
#include <string>
#include <thread>
#include <type_traits>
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

    const Vector2D kScreen { 1920.0f, 1080.0f };

    struct ResultScreen {
        render::DrawRect ground {};
        std::vector<render::DrawText> texts {};
        bool groundIsFirst { false };
    };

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

        void have(const int gold, const int mana, const int freeSupply = 5) {
            const auto lock = sim.world().acquireWriteLock();
            auto resources = sim.world().playerResources(TeamId::Player);
            resources.gold = gold;
            resources.mana = mana;
            resources.foodCapacity = std::max(20, freeSupply);
            resources.foodUsed = resources.foodCapacity - freeSupply;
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
        // A frame as GameScene draws it, under its lock, while the next tick already waits for the
        // world. A second read lock inside the frame would never return.
        void drawWhileATickWaits(const std::string& what) {
            std::mutex mutex;
            std::condition_variable done;
            bool drawn = false;
            std::jthread watchdog([&] {
                std::unique_lock lock(mutex);
                if (!done.wait_for(lock, std::chrono::seconds(10), [&] { return drawn; })) {
                    std::cerr << "[rts_command_card] FAIL: the game freezes with " << what << " selected\n";
                    std::_Exit(1);
                }
            });
            std::jthread tick;
            {
                const auto lock = sim.world().acquireReadLock();
                tick = std::jthread([this] { const auto write = sim.world().acquireWriteLock(); });
                std::this_thread::sleep_for(std::chrono::milliseconds(50));
                m_ui.syncWithWorld();
                m_ui.update();
                m_ui.render();
            }
            const std::lock_guard lock(mutex);
            drawn = true;
            done.notify_one();
        }

        render::HudTrainOption train(const std::size_t index) { return selected(*barracks).trainOptions.at(index); }
        render::HudBuildOption build(const std::size_t index) { return selected(*worker).buildOptions.at(index); }

        // What lies over the match but is no part of the console.
        ResultScreen resultScreen() {
            m_camera.setViewportSize(kScreen);
            hud();
            ResultScreen screen;
            for (const auto& item : m_queue.commands()) {
                if (item.layer != render::RenderLayer::UI) continue;
                if (const auto* rect = std::get_if<render::DrawRect>(&item.data)) {
                    screen.ground = *rect;
                    screen.groundIsFirst = screen.texts.empty();
                } else if (const auto* text = std::get_if<render::DrawText>(&item.data)) {
                    screen.texts.push_back(*text);
                }
            }
            return screen;
        }

        // The resources whose picture is sent to the panel by the last frame.
        std::string pictureInTheHud() const {
            std::string found;
            for (const auto& item : m_queue.commands()) {
                const auto* sprite = std::get_if<render::DrawSprite>(&item.data);
                if (!sprite || !sprite->showInHud) continue;
                found += sprite->texturePath.contains("/terrain/gold_") ? "gold" : sprite->texturePath.contains("mana_vein") ? "mana" : sprite->texturePath;
            }
            return found;
        }

        void choose(const char* building) {
            m_router.dispatch(command::BuildMenuSelectCommand(rts::test::buildingId(building)));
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

        void press(const rts::core::model::Key key, const bool repeated = false) {
            m_router.dispatch(command::KeyPressedCommand(key, rts::core::model::Scan::Unknown,
                                                         rts::core::model::KeyModifier::None, repeated));
        }
        // Down and up again at the place in the world. What the game is told, one letter for each order:
        // Select, Build, Move, attack-move (A), Patrol, Gather, Repair, or a plain right-click (X).
        std::string click(const Vector2D& at, const bool left) {
            m_bus.clear();
            const auto onScreen = m_camera.worldToScreen(at);
            if (left) {
                m_router.dispatch(command::MouseLeftPressedCommand(onScreen));
                m_router.dispatch(command::MouseLeftReleasedCommand(onScreen));
            } else {
                m_router.dispatch(command::MouseRightPressedCommand(onScreen));
            }
            return told();
        }
        std::string minimap(const bool right, const bool drag = false) {
            m_bus.clear();
            m_router.dispatch(command::MinimapCommand(0.5f, 0.5f, right, drag));
            return told();
        }
        Vector2D cameraAt() const { return m_camera.position(); }

        SimHarness sim;
        std::shared_ptr<Building> hall, barracks;
        std::shared_ptr<Unit> worker;

    private:
        std::string told() {
            std::string orders;
            command::LogicCommandPtr sent;
            while (m_bus.tryPop(sent)) {
                const auto is = [&sent]<typename T>(std::type_identity<T>) { return dynamic_cast<const T*>(sent.get()) != nullptr; };
                orders += is(std::type_identity<command::SelectCommand> {}) ? 'S' : is(std::type_identity<command::BuildCommand> {}) ? 'B'
                    : is(std::type_identity<command::AttackMoveCommand> {}) ? 'A' : is(std::type_identity<command::MoveCommand> {}) ? 'M'
                    : is(std::type_identity<command::PatrolCommand> {}) ? 'P' : is(std::type_identity<command::GatherCommand> {}) ? 'G'
                    : is(std::type_identity<command::RepairCommand> {}) ? 'R' : is(std::type_identity<command::AttackCommand> {}) ? 'X' : '?';
            }
            return orders;
        }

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
        expect(rts::core::manager::unitAbout(rts::test::unitId("worker")).empty(), "a type without a description says nothing");
        const rts::core::world::GameWorld world;
        const Building barracks(BuildingType::Barracks, {}, TeamId::Player);
        expectShown(rts::core::manager::trainTooltip(world, barracks, rts::test::unitId("warrior"), {}).title, "Warrior",
                    "a unit without a name in the texts");
        expectShown(rts::core::manager::buildTooltip(world, TeamId::Player, rts::test::buildingId("town_hall"), {}).title,
                    "Town Hall", "a building without a name in the texts");
    }

    void testTraining() {
        Card card;
        card.have(55, 15, 2);
        const auto warrior = card.train(0).tooltip, pikeman = card.train(1).tooltip;
        expectShown(warrior.title + ", " + pikeman.title, "전사, 창병", "the names");
        expectShown(shown(warrior.costs), "55 | 2 | 9초", "a warrior for exactly what the player has");
        expectShown(shown(pikeman.costs), "40 | 15 | 2 | 9초", "a pikeman for exactly what the player has");
        expect(warrior.lines.empty() && pikeman.lines.empty(), "nothing else to say about a unit that can be trained");
        expectShown(warrior.hotkey + "," + pikeman.hotkey, "T,", "the key trains the first unit");
        const auto& icons = pikeman.costs;
        expect(icons.size() == 4 && icons[0].iconKey == "resource.gold.6" && icons[1].iconKey == "resource.mana" &&
                   icons[2].iconKey == "resource.meat" && icons[3].iconKey.empty(),
               "every price has the picture of its resource");

        card.have(54, 14, 2);
        expectShown(shown(card.train(0).tooltip.costs), "55! | 2 | 9초", "too little gold");
        expectShown(shown(card.train(0).tooltip.lines), "금이 1 부족합니다!", "too little gold");
        expectShown(shown(card.train(1).tooltip.costs), "40 | 15! | 2 | 9초", "too little mana");
        expectShown(shown(card.train(1).tooltip.lines), "마정석이 1 부족합니다!", "too little mana");

        card.have(500, 500, 1);
        expectShown(shown(card.train(0).tooltip.costs), "55 | 2! | 9초", "no room for more units");
        expectShown(shown(card.train(0).tooltip.lines), "인구가 가득 찼습니다. 집을 더 지어야 합니다!", "no room for more units");
        card.have(0, 0, 0);
        expectShown(shown(card.train(1).tooltip.costs), "40! | 15! | 2! | 9초", "all of it missing");
    }

    // What the price does not show.
    void testBuildingsThatCannotTrain() {
        Card card;
        card.have(5000, 5000);
        for (int i = 0; i < Building::kMaxTrainQueue; ++i) card.barracks->trainUnit(rts::test::unitId("warrior"));
        const auto queued = card.train(0);
        expectShown(shown(queued.tooltip.costs), "55 | 2 | 9초", "a full queue");
        expectShown(shown(queued.tooltip.lines), "생산 대기열이 가득 찼습니다!", "a full queue");

        Card site;
        site.have(5000, 5000);
        site.barracks->beginConstruction(20.0f, 80.0f);
        expectShown(shown(site.train(0).tooltip.lines), "아직 짓고 있는 건물입니다!", "a building site");
    }

    void testBuildings() {
        Card card;
        card.have(150, 0, 0);
        const auto hall = card.build(0).tooltip, barracks = card.build(2).tooltip;
        expectShown(hall.title + ", " + barracks.title, "본진, 병영", "the names");
        expectShown(shown(hall.costs), "400! | 30초", "a hall that is too expensive");
        expectShown(shown(hall.lines), "금이 250 부족합니다!", "a hall that is too expensive");
        expectShown(shown(barracks.costs), "150 | 25초", "a barracks for exactly what the player has");
        expectShown(shown(barracks.lines), "필요 건물: 본진", "a barracks next to its hall");

        // An unfinished hall does not count. It is said once, and the price still shows.
        card.have(100, 0);
        card.hall->beginConstruction(30.0f, 150.0f);
        const auto locked = card.build(2).tooltip;
        expectShown(shown(locked.lines), "필요 건물: 본진!", "a barracks without a hall");
        expectShown(shown(locked.costs), "150! | 25초", "a barracks without a hall");
    }

    // The left button places the chosen building and selects nothing. The right one puts it away.
    void testPlacing() {
        const Vector2D free { 640.0f, 640.0f };
        Card card;
        card.have(5000, 5000);
        card.selected(*card.worker);
        expectShown(card.click(free, true), "S", "a left click with nothing armed");
        expectShown(card.click(free, false), "X", "a right click with nothing armed");

        card.choose("barracks");
        expectShown(card.click(card.hall->getPosition(), true), "B", "a site that is taken is ordered, to be told why");
        expect(!card.showsFreeSite(card.hall->getPosition()), "and the building stays armed for another site");
        expectShown(card.click(free, true), "B", "a free site");
        expectShown(card.click(free, true), "S", "the click after that selects");

        card.choose("barracks");
        expectShown(card.click(free, false), "", "a right click puts the building away");
        expectShown(card.click(free, false), "X", "and the next one is an order again");

        card.choose("barracks");
        expectShown(card.minimap(true), "", "a right click on the minimap puts it away too");
        card.choose("barracks");
        expectShown(card.minimap(false), "", "nothing is built through the minimap");
        expectShown(card.click(free, true), "B", "the building is still armed after a look elsewhere");

        // Without the worker the left button selects again.
        card.choose("barracks");
        card.selected(*card.barracks);
        expectShown(card.click(free, true), "S", "a building that nobody is there to build");
    }

    // A key arms an order and the left button gives it, once.
    void testArmedOrders() {
        using rts::core::model::Key;
        const Vector2D at { 640.0f, 640.0f };
        Card card;
        card.selected(*card.worker);
        for (const auto& [key, order] : { std::pair { Key::M, "M" }, std::pair { Key::A, "A" }, std::pair { Key::P, "P" },
                                          std::pair { Key::G, "G" }, std::pair { Key::R, "R" } }) {
            card.press(key);
            expectShown(card.click(at, true), order, "a key and a left click");
            expectShown(card.click(at, true), "S", "the next left click");
            card.press(key);
            expectShown(card.click(at, false), "", "a right click instead");
            expectShown(card.click(at, true), "S", "the left click after that");
        }

        // On the minimap too. The camera stays, however the mouse moves before the button is up.
        const auto camera = card.cameraAt();
        card.press(Key::A);
        expectShown(card.minimap(false), "A", "an armed order on the minimap");
        expectShown(card.minimap(false, true), "", "a drag after it");
        expect(card.cameraAt() == camera, "the camera stays where it was");
        expectShown(card.minimap(false), "", "the next press on the minimap");
        expect(!(card.cameraAt() == camera), "moves the camera");

        card.selected(*card.barracks);
        card.press(Key::M);
        expectShown(card.click(at, true), "M", "the rally point of a building");
        card.press(Key::A);
        expectShown(card.click(at, true), "S", "a building cannot attack");
    }

    // Trains the first unit on the card, once by its button and once by the key, and takes one back.
    // Each time the queue on the card has to follow, and `other` must not notice.
    void expectCardWorks(Card& card, const Building& other, const std::string& unit, const std::string& what) {
        const auto before = card.hud();
        expect(before.selectedCount == 2 && before.takesOrders, what + ": two are selected");
        expect(!before.trainOptions.empty() && before.trainOptions[0].tooltip.title == unit &&
                   !before.trainOptions[0].locked, what + ": the card offers the unit \"" + unit + "\"");
        if (before.trainOptions.empty()) return;

        const auto type = before.trainOptions[0].unit;
        const auto& picture = before.trainOptions[0].iconKey;
        card.sim.send(command::TrainUnitCommand(-1, type));
        const auto byButton = card.hud();
        expect(byButton.trainQueueCount == 1 && byButton.trainQueue[0].iconKey == picture,
               what + ": the button trains what it says");
        card.sim.send(command::TrainUnitCommand(-1));
        const auto byKey = card.hud();
        expect(byKey.trainQueueCount == 2 && byKey.trainQueue[1].iconKey == picture, what + ": and so does the key");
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
            card.sim.send(command::TrainUnitCommand(-1));
            expect(card.barracks->trainQueueSize() == 1, "a fallen hall leaves the order to the barracks");
        }
        {
            Card card;
            card.have(5000, 5000);
            card.selected(*card.barracks);
            card.sim.send(command::TrainUnitCommand(-1));
            expect(card.barracks->trainQueueSize() == 1 && card.hall->trainQueueSize() == 0,
                   "a building that is not selected takes no orders");
        }
    }

    // Several barracks train as one. The youngest of them is still a site.
    void testBarracksThatTrainTogether() {
        using rts::core::world::RefusalReason;
        Card card;
        card.have(9000, 9000, 40);
        {
            // Room for all of them, also once the supply is counted.
            const auto lock = card.sim.world().acquireWriteLock();
            card.sim.world().addElement(std::make_shared<Building>(BuildingType::TownHall, Vector2D { 1700.0f, 1700.0f }, TeamId::Player));
        }
        const auto put = [&](const Vector2D& at, const int team) {
            auto building = std::make_shared<Building>(BuildingType::Barracks, at, team);
            const auto lock = card.sim.world().acquireWriteLock();
            card.sim.world().addElement(building);
            return building;
        };
        const auto second = put({ 1200.0f, 900.0f }, TeamId::Player), site = put({ 900.0f, 1200.0f }, TeamId::Player);
        const auto unpicked = put({ 1200.0f, 1200.0f }, TeamId::Player), enemy = put({ 1500.0f, 900.0f }, TeamId::Enemy);
        site->beginConstruction(20.0f, 80.0f);
        const auto pick = [&](const std::vector<std::shared_ptr<Building>>& buildings) {
            card.sim.select(buildings.front()->entityId());
            for (const auto& building : buildings) {
                if (building == buildings.front()) continue;
                card.sim.send(command::SelectCommand(building->getPosition(), building->getPosition(), true));
            }
        };
        const auto queues = [&] {
            std::string text;
            for (const auto& building : { card.barracks, second, site, unpicked, enemy }) {
                text += (text.empty() ? "" : " ") + std::to_string(building->trainQueueSize());
            }
            return text;
        };
        const auto train = [&](const int times) {
            for (int i = 0; i < times; ++i) card.sim.send(command::TrainUnitCommand(-1));
        };
        const auto cancel = [&] { card.sim.send(command::CancelProductionCommand(-1)); };

        // Whatever was picked first, the oldest is filled first.
        pick({ enemy, site, second, card.barracks });
        expect(card.hud().selectedCount == 4, "four are selected");
        const int gold = card.sim.world().playerResources(TeamId::Player).gold;
        const int price = rts::core::data::DataRegistry::global().unit(rts::UnitType::Warrior).cost().gold;
        std::string steps;
        for (int i = 0; i < 5; ++i) {
            train(1);
            steps += queues() + "; ";
        }
        expectShown(steps, "1 0 0 0 0; 1 1 0 0 0; 2 1 0 0 0; 2 2 0 0 0; 3 2 0 0 0; ", "five orders");
        expect(card.sim.world().playerResources(TeamId::Player).gold == gold - 5 * price, "each unit is paid once");

        // The panel shows the units of all of them. Those that are under way come first.
        card.sim.tick(30);
        const auto together = card.hud();
        expect(together.trainQueueCount == 5 && together.trainQueue.size() == 5 && together.trainQueueCapacity == 10,
               "the panel shows five of ten places, and none for the site");
        for (std::size_t i = 0; i < together.trainQueue.size(); ++i) {
            expect((together.trainQueue[i].progress01 > 0.0f) == (i < 2), "two units are under way, place " + std::to_string(i));
        }
        expect(together.trainProgress01 == together.trainQueue.front().progress01, "the bar is that of the first unit");

        // Cancelling goes the same way back, and the money returns.
        steps.clear();
        for (int i = 0; i < 6; ++i) {
            cancel();
            steps += queues() + "; ";
        }
        expectShown(steps, "2 2 0 0 0; 2 1 0 0 0; 1 1 0 0 0; 1 0 0 0 0; 0 0 0 0 0; 0 0 0 0 0; ", "six times cancel");
        expect(card.sim.world().playerResources(TeamId::Player).gold == gold, "all the money is back");

        // A barracks that is busy already is left alone until the other one has caught up.
        pick({ second });
        train(3);
        expect(card.hud().trainQueueCapacity == 5, "one barracks has five places");
        pick({ card.barracks, second, site });
        train(2);
        expectShown(queues(), "2 3 0 0 0", "two orders next to a busy barracks");
        cancel();
        expectShown(queues(), "2 2 0 0 0", "the longest queue gives one back");

        // Full is when all of them are. Then the button is locked, and the order gets one answer.
        train(5);
        expect(!card.hud().trainOptions.at(0).locked, "one place is left");
        train(1);
        const auto& refusals = rts::core::world::refusalEvents(card.sim.world());
        expect(card.hud().trainOptions.at(0).locked && refusals.empty(), "no place is left");
        train(1);
        expectShown(queues(), "5 5 0 0 0", "ten units");
        expect(refusals.size() == 1 && refusals.front().refusal.reason == RefusalReason::QueueFull, "the queue is full");

        // As soon as the site is finished it helps.
        site->advanceConstruction(20.0f);
        expect(site->isComplete() && !card.hud().trainOptions.at(0).locked && card.hud().trainQueueCapacity == 15,
               "a finished site brings five places");
        train(1);
        expectShown(queues(), "5 5 1 0 0", "the finished site trains");

        // The panel describes the oldest one. If that is a site, the others train all the same.
        card.barracks->beginConstruction(20.0f, 80.0f);
        const auto shownSite = card.hud();
        expect(shownSite.underConstruction && !shownSite.trainOptions.at(0).locked, "a site does not lock the others");
        train(1);
        expectShown(queues(), "0 5 2 0 0", "an older site is passed over");
        pick({ card.barracks });
        train(1);
        expect(refusals.back().refusal.reason == RefusalReason::UnderConstruction && queues() == "0 5 2 0 0",
               "a site on its own refuses");
    }

    bool hasLatinLetters(const std::string& text) {
        return std::ranges::any_of(text, [](const char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); });
    }

    // Everything that can be selected, in words from data/strings. The code knows only English names.
    void testThePanelIsTranslated() {
        Card card;
        card.have(5000, 5000);
        const auto check = [&](const rts::core::model::IGameElement& element, const std::string& name, const std::string& state) {
            const auto panel = card.selected(element);
            expectShown(panel.primaryName + ": " + panel.action, name + ": " + state, "the panel");
            const auto isTranslated = [&](const std::string& label) {
                expect(!label.empty() && !hasLatinLetters(label), name + " shows the text \"" + label + "\"");
            };
            for (const auto& option : panel.trainOptions) isTranslated(option.label);
            for (const auto& option : panel.buildOptions) isTranslated(option.label);
            for (const auto& item : panel.trainQueue) isTranslated(item.label);
        };
        check(*card.worker, "일꾼", "대기 중");
        check(*card.hall, "본진", "대기 중");
        check(*card.sim.resources(rts::core::model::ResourceNode::ResourceType::Gold).front(), "금광", "");
        card.selected(*card.barracks);
        for (const auto type : { "warrior", "pikeman" }) {
            card.sim.send(command::TrainUnitCommand(-1, rts::test::unitId(type)));
        }
        check(*card.barracks, "병영", "훈련 중");
        card.barracks->beginConstruction(20.0f, 80.0f);
        check(*card.barracks, "병영", "건설 중");

        // A hurt hall next to its worker: building and repairing are one action in the rules.
        card.hall->takeDamage(card.hall->getMaxHp() * 0.5f, nullptr);
        card.selected(*card.worker);
        card.sim.send(command::RepairCommand(card.hall->getPosition()));
        const bool repairs = card.sim.tickUntil([&] { return card.worker->getAction() == rts::core::model::ActionType::Build; }, 600);
        expect(repairs, "the worker reaches the hall");
        check(*card.worker, "일꾼", "수리 중");

        const auto nothing = [&] {
            card.sim.send(command::SelectCommand(Vector2D { 1900.0f, 1000.0f }, Vector2D { 1901.0f, 1001.0f }));
            return card.hud();
        }();
        expect(!nothing.hasPrimaryUnit && nothing.primaryName.empty(), "nothing is selected");
    }

    // The unit that the first one hits until one of them is dead. They start in reach of the archer.
    bool wins(const char* first, const char* second) {
        Card card;
        const auto one = std::make_shared<Unit>(rts::test::unitId(first)), other = std::make_shared<Unit>(rts::test::unitId(second));
        {
            const auto lock = card.sim.world().acquireWriteLock();
            one->setPosition({ 1200.0f, 600.0f });
            other->setPosition({ 1400.0f, 600.0f });
            one->setTeamId(TeamId::Player);
            other->setTeamId(TeamId::Enemy);
            card.sim.world().addElement(one);
            card.sim.world().addElement(other);
        }
        const bool over = card.sim.tickUntil([&] { return one->getHp() <= 0.0f || other->getHp() <= 0.0f; }, 1800);
        expect(over, "a duel comes to an end");
        return one->getHp() > 0.0f;
    }

    // What a unit is for and whom it beats. The second comes from the damage table, so it is held
    // against real fights.
    void testTheRoleOfAUnit() {
        Card card;
        const auto& registry = rts::core::data::DataRegistry::global();
        float y = 600.0f;
        const auto role = [&](const char* id) {
            const auto unit = std::make_shared<Unit>(rts::test::unitId(id));
            {
                const auto lock = card.sim.world().acquireWriteLock();
                unit->setPosition({ 1200.0f, y += 100.0f });
                unit->setTeamId(TeamId::Player);
                card.sim.world().addElement(unit);
            }
            const auto panel = card.selected(*unit);
            expect(!panel.about.empty() && !hasLatinLetters(panel.about), panel.primaryName + " says what it is for");
            return "+" + panel.strongAgainst + " -" + panel.weakAgainst;
        };
        expectShown(role("warrior"), "+궁수, 창병 -노포, 마법사, 천마, 사제", "the warrior");
        expectShown(role("archer"), "+경기병, 마법사 -노포, 투석기, 기사, 사제, 전사", "the archer");
        // Those on the ground that cannot reach it are beaten as well.
        expectShown(role("pegasus"), "+투석기, 경기병, 기사, 마법사, 창병, 전사 -노포, 사제", "the pegasus");
        // Beaten by everyone, which its description says.
        expectShown(role("worker"), "+ -", "the worker");
        expect(wins("warrior", "archer") && !wins("archer", "warrior"), "the warrior beats the archer");

        const auto hall = card.selected(*card.hall), barracks = card.selected(*card.barracks);
        expect(!hall.about.empty() && !barracks.about.empty() && hall.about != barracks.about, "a building says what it is for");
        expect(hall.strongAgainst.empty() && hall.weakAgainst.empty(), "a building has no matchups");
        const auto& mine = *card.sim.resources(rts::core::model::ResourceNode::ResourceType::Gold).front();
        expectShown(card.selected(mine).about, registry.text("resource.gold.about"), "the gold mine");
        const auto& tree = *card.sim.resources(rts::core::model::ResourceNode::ResourceType::Mana).front();
        expectShown(card.selected(tree).about, registry.text("resource.mana.about"), "the mana");
        expect(card.pictureInTheHud() == "mana", "the panel shows the picture of the mana");
        card.selected(mine);
        expect(card.pictureInTheHud() == "gold", "the panel shows the picture of the gold mine");
    }

    // The renderer puts a note in place of a picture that is missing.
    void testThePictures() {
        const auto& registry = rts::core::data::DataRegistry::global();
        Card card;
        const auto enemyHall = card.sim.buildings(TeamId::Enemy, BuildingType::TownHall).front();
        const auto looksRight = [&](const Building& building, const std::string& picture, const bool inSight) {
            const auto portraits = card.selected(building).portraits;
            expect(portraits.size() == 1, picture + ": one is selected");
            expectShown(portraits.at(0).iconPath, picture, "the portrait");
            expectShown(card.pictureInTheHud(), inSight ? picture : "", "the picture from the game");
        };
        looksRight(*card.hall, "Buildings/Blue Buildings/Castle.png", true);
        looksRight(*card.barracks, "Buildings/Blue Buildings/Barracks.png", true);
        looksRight(*enemyHall, "Buildings/Red Buildings/Castle.png", false);
        {
            const auto lock = card.sim.world().acquireWriteLock();
            card.barracks->setTeamId(TeamId::Enemy);
            card.worker->setPosition(card.barracks->getPosition() + Vector2D { 0.0f, 120.0f });
        }
        card.sim.tick();  // now the worker sees it
        looksRight(*card.barracks, "Buildings/Red Buildings/Barracks.png", true);
        {
            const auto lock = card.sim.world().acquireWriteLock();
            card.barracks->setTeamId(TeamId::Player);
        }
        const auto* fallback = registry.sprite("command.default");
        const auto hasPicture = [&](const std::string& key) {
            const auto* clip = registry.sprite(key);
            expect(clip && fallback && clip->texture != fallback->texture, key + " has a picture of its own");
        };
        hasPicture("command.cancel");
        // The buttons of a worker and of a soldier, which stand side by side.
        for (const std::vector<std::string> card : { std::vector<std::string> { "move", "stop", "hold", "gather", "build", "repair", "attack_move" },
                                                     std::vector<std::string> { "move", "stop", "hold", "attack_move", "patrol" } }) {
            std::set<std::string> pictures;
            for (const auto& command : card) {
                hasPicture("command." + command);
                if (const auto* clip = registry.sprite("command." + command)) pictures.insert(clip->texture);
            }
            expect(pictures.size() == card.size(), "no two buttons of a card have the same picture");
        }
        for (const auto& option : card.selected(*card.barracks).trainOptions) hasPicture(option.iconKey);
        for (const auto& option : card.selected(*card.worker).buildOptions) hasPicture(option.iconKey);
    }

    // The match goes on behind the result, so its words need a dark ground.
    void testTheResultCanBeRead() {
        using rts::core::world::GameResult;
        Card card;
        expect(card.resultScreen().texts.empty(), "a running match shows no result");
        for (const auto result : { GameResult::Victory, GameResult::Defeat }) {
            {
                const auto lock = card.sim.world().acquireWriteLock();
                card.sim.world().setGameResult(result);
            }
            const auto [ground, texts, groundIsFirst] = card.resultScreen();
            expect(texts.size() >= 3 && groundIsFirst, "the ground lies under the result, the numbers and the hint");
            expect(ground.look == render::BoxLook::Panel && (ground.color & 0xFFu) >= 0x80u, "the ground is the panel of the menus");
            expect(ground.rect.left() >= 0.0f && ground.rect.right() <= kScreen.x, "the panel is on the screen");
            for (const auto& text : texts) {
                expect(ground.rect.top() < text.pos.y &&
                       ground.rect.bottom() > text.pos.y + static_cast<float>(text.size) * 1.3f,
                       "the ground holds \"" + text.text + "\"");
            }
        }
    }

    // A key that is missing from data/strings shows up on the screen as it is, and most of them are used
    // by the renderer, which no test can run. So this reads the keys from the code.
    void testEveryKeyHasItsText() {
        const std::regex key(R"re("((hud|state|lobby|result|menu|pause|alert|resource|tooltip)\.[a-z_]+(\.about)?)")re");
        std::set<std::string> found;
        for (const auto& entry : std::filesystem::recursive_directory_iterator(RTS_SOURCE_DIR)) {
            if (entry.path().extension() != ".cpp") continue;
            std::ifstream file(entry.path(), std::ios::binary);
            const std::string code { std::istreambuf_iterator<char>(file), {} };
            for (std::sregex_iterator it(code.begin(), code.end(), key), end; it != end; ++it) found.insert((*it)[1]);
        }
        const auto& registry = rts::core::data::DataRegistry::global();
        for (const auto& name : found) {
            // Pictures have keys as well: "resource.meat".
            expect(registry.text(name) != name || registry.sprite(name), "\"" + name + "\" has no text");
        }
        expect(found.contains("hud.range") && found.contains("lobby.start") && found.contains("result.victory"),
               "the keys of the code were found");
    }

    void testAFrameNeverWaitsForItself() {
        Card card;
        card.drawWhileATickWaits("nothing");
        card.sim.select(card.worker->entityId());
        card.drawWhileATickWaits("a worker");
        card.choose("barracks");
        card.drawWhileATickWaits("a worker and a site");
        card.sim.select(card.barracks->entityId());
        card.drawWhileATickWaits("a barracks");
        card.selectBoth(*card.worker, *card.barracks);
        card.drawWhileATickWaits("a worker and a barracks");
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
                const auto younger = std::make_shared<Unit>(rts::test::unitId("worker"));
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
                card.choose("barracks");
                expect(card.showsFreeSite(site) == !olderIsStuck, what + ": the site has the wrong colour");
                card.sim.send(command::BuildCommand(rts::test::buildingId("barracks"), site));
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
            const auto builder = std::make_shared<Unit>(rts::test::unitId("worker"));
            const auto warrior = std::make_shared<Unit>(rts::test::unitId("warrior"));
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
            card.sim.send(command::BuildCommand(rts::test::buildingId("barracks"), Vector2D { 640.0f, 640.0f }));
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
    rts::test::loadOldRaces();
    testTraining();
    testBuildingsThatCannotTrain();
    testBuildings();
    testPlacing();
    testArmedOrders();
    testSeveralBuildings();
    testBarracksThatTrainTogether();
    testSeveralWorkers();
    testAFrameNeverWaitsForItself();
    testThePanelIsTranslated();
    testTheRoleOfAUnit();
    testThePictures();
    testTheResultCanBeRead();
    testEveryKeyHasItsText();

    if (g_failures != 0) {
        std::cerr << "[rts_command_card] " << g_failures << " check(s) failed\n";
        return 1;
    }
    std::cout << "[rts_command_card] all checks passed\n";
    return 0;
}

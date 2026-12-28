// The lobby: which maps it offers, how one is chosen and remembered, and what its page looks like.

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <variant>
#include <vector>

#include <process.h>

#include "core/app/SessionContext.hpp"
#include "core/command/LogicCommand.hpp"
#include "core/command/LogicCommandBus.hpp"
#include "core/command/UICommand.hpp"
#include "core/data/DataPaths.hpp"
#include "core/data/DataRegistry.hpp"
#include "core/manager/CameraManager.hpp"
#include "core/map/MapList.hpp"
#include "core/render/RenderCommand.hpp"
#include "core/render/RenderQueue.hpp"
#include "core/world/GameWorld.hpp"
#include "game/game/GameLogicManager.hpp"
#include "game/lobby/LobbyUIManager.hpp"

namespace {
    namespace command = rts::core::command;
    namespace render = rts::core::render;
    using rts::core::app::SessionContext;
    using rts::core::app::UserSettings;
    using rts::core::model::Rect;
    using rts::core::model::Vector2D;

    const std::string kData = rts::core::data::DataRoot;
    constexpr std::uint32_t kChosenBorder = 0xFFD54AFFu;

    int g_failures = 0;

    void expect(const bool condition, const std::string& message) {
        if (!condition) {
            std::cerr << "[rts_lobby] FAIL: " << message << '\n';
            ++g_failures;
        }
    }

    // A folder for the settings and for maps.json files of our own. Gone at the end.
    class Folder {
    public:
        Folder() : m_path(std::filesystem::temp_directory_path() / ("rts_lobby_" + std::to_string(_getpid()))) {
            std::filesystem::create_directories(m_path / "maps");
        }
        ~Folder() {
            std::error_code ec;
            std::filesystem::remove_all(m_path, ec);
        }
        std::string path() const { return m_path.string(); }
        std::string settings() const { return (m_path / "settings.json").string(); }
        void write(const char* file, const std::string& content) const { std::ofstream(m_path / file) << content; }

    private:
        std::filesystem::path m_path;
    };

    class Lobby {
    public:
        explicit Lobby(const Vector2D& size = { 1920.0f, 1080.0f }) : ui(m_router, m_bus, m_queue, m_camera) {
            m_camera.setViewportSize(size);
        }

        struct Frame {
            std::vector<render::DrawText> texts;
            std::vector<render::DrawRect> rects;

            bool has(const std::string& text) const {
                return std::ranges::any_of(texts, [&](const auto& t) { return t.text == text; });
            }
            // The smallest box around this text.
            const render::DrawRect* boxOf(const std::string& text) const {
                const auto at = std::ranges::find_if(texts, [&](const auto& t) { return t.text == text; });
                const render::DrawRect* found = nullptr;
                if (at == texts.end()) return found;
                for (const auto& rect : rects) {
                    if (rect.rect.contains(at->pos) && (!found || rect.rect.width() < found->rect.width())) found = &rect;
                }
                return found;
            }
            // The map that is marked as the chosen one.
            std::string chosen() const {
                for (const auto& text : texts) {
                    const auto* box = boxOf(text.text);
                    if (!text.centered && box && box->border_color == kChosenBorder) return text.text;
                }
                return {};
            }
            // The picture of the map: the largest square.
            Rect picture() const {
                Rect found { { 0.0f, 0.0f }, { 0.0f, 0.0f } };
                for (const auto& r : rects) {
                    if (std::abs(r.rect.width() - r.rect.height()) < 1.0f && r.rect.width() > found.width()) found = r.rect;
                }
                return found;
            }
        };
        Frame frame() {
            ui.render();
            Frame frame;
            for (const auto& item : m_queue.commands()) {
                if (const auto* text = std::get_if<render::DrawText>(&item.data)) frame.texts.push_back(*text);
                if (const auto* rect = std::get_if<render::DrawRect>(&item.data)) frame.rects.push_back(*rect);
            }
            return frame;
        }
        bool click(const std::string& label) {
            const auto now = frame();
            const auto* box = now.boxOf(label);
            if (!box || box->rect.width() > 700.0f) return false;  // the ground is no button
            m_router.dispatch(command::MouseLeftPressedCommand(Vector2D {
                (box->rect.left() + box->rect.right()) * 0.5f, (box->rect.top() + box->rect.bottom()) * 0.5f }));
            return true;
        }
        // Did the lobby ask for the match?
        bool started() {
            command::LogicCommandPtr sent;
            bool game = false;
            while (m_bus.tryPop(sent)) {
                const auto* change = dynamic_cast<const command::SceneChangeCommand*>(sent.get());
                game = game || (change && change->sceneName() == "game");
            }
            return game;
        }

    private:
        command::LogicCommandBus m_bus;
        command::UICommandRouter m_router;
        render::RenderQueue m_queue;
        rts::core::manager::CameraManager m_camera;

    public:
        rts::core::manager::LobbyUIManager ui;
    };

    std::string mapOfTheMatch() { return SessionContext::instance().matchConfig().mapPath; }

    void testTheList(const Folder& folder) {
        const auto maps = rts::core::map::loadMapList(kData);
        expect(maps.size() == 2 && maps[0].id == "canyon" && maps[1].id == "field", "the game has two maps");
        expect(!maps.empty() && maps[0].path == kData + "/maps/portfolio.tmx", "the first is the one there always was");

        folder.write("maps/a.json", "{}");
        folder.write("maps.json", R"({ "maps": [ { "id": "a", "file": "maps/a.json" }, { "id": "gone", "file": "maps/gone.json" },
            { "file": "maps/a.json" }, { "id": "b" }, { "id": 5, "file": "maps/a.json" }, "text", null,
            { "id": "a", "file": "maps/a.json" }, { "id": "c", "file": "maps/a.json" } ] })");
        const auto some = rts::core::map::loadMapList(folder.path());
        expect(some.size() == 2 && some[0].id == "a" && some[1].id == "c", "what cannot be played is left out");
        for (const char* broken : { "", "[ 1,", "[]", "{}", R"({ "maps": 3 })" }) {
            folder.write("maps.json", broken);
            expect(rts::core::map::loadMapList(folder.path()).empty(), std::string("no maps in: ") + broken);
        }
    }

    void testChoosing(const Folder& folder) {
        auto& session = SessionContext::instance();
        session.useSettingsFile(folder.settings());
        auto settings = session.settings();
        settings.volume = 40;
        session.changeSettings(settings);
        session.setMatchConfig({});
        {
            Lobby lobby;
            expect(lobby.click("게임 시작") && !lobby.started(), "the start leads to the maps first");
            auto frame = lobby.frame();
            expect(frame.has("맵 고르기") && !frame.has("게임 시작"), "a page of its own");
            expect(frame.chosen() == "숲과 협곡" && frame.has("본진이 서로 멀고 길목이 좁습니다. 오래 준비해서 크게 싸웁니다"),
                   "the first map is chosen: " + frame.chosen());
            lobby.click("가까운 들판");
            frame = lobby.frame();
            expect(frame.chosen() == "가까운 들판" && frame.has("막힌 곳이 없고 본진이 가깝습니다. 싸움이 일찍 시작됩니다"),
                   "a click chooses another");
            expect(!lobby.started() && mapOfTheMatch().empty() && UserSettings::load(folder.settings()).map.empty(),
                   "to look at a map is not to play it");
            lobby.click("뒤로");
            expect(lobby.frame().has("게임 시작") && !lobby.started(), "back to the menu");

            lobby.click("게임 시작");
            expect(lobby.frame().chosen() == "숲과 협곡", "going back forgets what was not played");
            lobby.click("가까운 들판");
            session.setReplayToPlay("old.json");
            expect(lobby.click("시작") && lobby.started(), "the match starts");
            expect(mapOfTheMatch() == kData + "/maps/skirmish.json", "on the chosen map: " + mapOfTheMatch());
            expect(!session.takeReplayToPlay(), "and is no replay");
        }
        const auto kept = UserSettings::load(folder.settings());
        expect(kept.map == "field" && kept.volume == 40, "the map is kept in the file, next to the volume");

        // Another day.
        session.useSettingsFile(folder.settings());
        session.setMatchConfig({});
        Lobby lobby;
        lobby.click("게임 시작");
        expect(lobby.frame().chosen() == "가까운 들판", "the last map is chosen again");
        expect(lobby.click("시작") && lobby.started() && mapOfTheMatch() == kData + "/maps/skirmish.json",
               "two clicks play it again");

        // The match really is on it.
        command::LogicCommandBus bus;
        command::LogicCommandRouter router;
        rts::core::world::GameWorld world;
        auto config = session.matchConfig();
        config.recordReplay = false;
        rts::core::manager::GameLogicManager logic(bus, router, world, config);
        const auto map = rts::core::map::loadMap(kData + "/maps/skirmish.json");
        expect(world.getElements().size() == map.buildings.size() + map.units.size() + map.resources.size(),
               "the match has what is on the map");
    }

    void testOddSettings(const Folder& folder) {
        auto& session = SessionContext::instance();
        for (const char* settings : { R"({ "map": "gone" })", R"({ "map": 7 })", R"({ "volume": 30 })" }) {
            folder.write("settings.json", settings);
            session.useSettingsFile(folder.settings());
            session.setMatchConfig({});
            Lobby lobby;
            lobby.click("게임 시작");
            expect(lobby.frame().chosen() == "숲과 협곡", std::string("the first map with the settings ") + settings);
        }

        // RTS_MAP names a map that is in no list. It starts at once, as it always did.
        _putenv_s("RTS_MAP", "some/where.json");
        session.setMatchConfig(rts::core::app::MatchConfig::fromEnvironment());
        _putenv_s("RTS_MAP", "");
        Lobby lobby;
        lobby.click("게임 시작");
        expect(lobby.started() && mapOfTheMatch() == "some/where.json", "a map from outside is not asked about");
        expect(UserSettings::load(folder.settings()).map.empty(), "and not remembered");
        session.setMatchConfig(rts::core::app::MatchConfig::fromEnvironment());
        Lobby other;
        other.click("게임 시작");
        expect(!other.started(), "without it the lobby asks");
    }

    void testThePage(const Folder& folder) {
        auto& session = SessionContext::instance();
        folder.write("settings.json", "{}");
        session.useSettingsFile(folder.settings());
        session.setMatchConfig({});
        for (const Vector2D size : { Vector2D { 1280.0f, 720.0f }, { 1920.0f, 1080.0f }, { 3840.0f, 2160.0f } }) {
            const std::string at = std::to_string(static_cast<int>(size.x)) + ": ";
            Lobby lobby(size);
            lobby.click("게임 시작");
            for (const char* map : { "숲과 협곡", "가까운 들판" }) {
                lobby.click(map);
                const auto frame = lobby.frame();
                const auto picture = frame.picture();
                expect(picture.width() >= 300.0f, at + "the picture is large enough");
                for (const auto& r : frame.rects) {
                    if (r.rect.width() == size.x) continue;
                    expect(r.rect.left() >= 0.0f && r.rect.top() >= 0.0f && r.rect.right() <= size.x && r.rect.bottom() <= size.y,
                           at + "everything is on the screen");
                    const bool apart = r.rect.right() <= picture.left() || r.rect.top() >= picture.bottom();
                    const bool inside = r.rect.left() >= picture.left() && r.rect.right() <= picture.right() &&
                                        r.rect.top() >= picture.top() && r.rect.bottom() <= picture.bottom();
                    expect(apart || inside, at + "nothing sticks out of the picture");
                }
                for (const auto& text : frame.texts) {
                    const float bottom = text.pos.y + static_cast<float>(text.size) * 1.3f;
                    expect(text.pos.x < picture.left() || text.pos.y >= picture.bottom() || bottom <= picture.top(),
                           at + text.text + " is off the picture");
                }
                const auto* start = frame.boxOf("시작");
                const auto about = std::ranges::find_if(frame.texts, [](const auto& t) { return t.text.contains("본진"); });
                expect(start && about != frame.texts.end() && about->pos.y + 26.0f < start->rect.top(),
                       at + "the description is above the buttons");
            }
        }
    }

    void testThePicture() {
        SessionContext::instance().setMatchConfig({});
        Lobby lobby;
        lobby.click("게임 시작");
        const auto canyon = lobby.frame();
        lobby.click("가까운 들판");
        const auto field = lobby.frame();
        const auto count = [](const Lobby::Frame& frame, const std::uint32_t color) {
            return std::ranges::count(frame.rects, color, &render::DrawRect::color);
        };
        constexpr std::uint32_t kBlocked = 0x3C7F93FFu, kGold = 0xFFD54AFFu, kWood = 0x24491FFFu, kBlue = 0x5AB4FFFFu, kRed = 0xFF6B5EFFu;
        expect(count(canyon, kBlocked) > 20 && count(field, kBlocked) == 0, "only the canyon has walls");
        const auto map = rts::core::map::loadMap(kData + "/maps/skirmish.json");
        const auto gold = std::ranges::count(map.resources, rts::core::model::ResourceNode::ResourceType::Gold,
                                             &rts::core::map::MapData::ResourceSpawn::type);
        expect(count(field, kGold) == gold && count(field, kWood) == static_cast<std::ptrdiff_t>(map.resources.size()) - gold,
               "gold and wood");
        expect(count(field, kBlue) == 2 && count(field, kRed) == 2, "the buildings of both players");

        // The player's hall is at 320, 440 of 4096.
        const auto picture = field.picture();
        const auto hall = std::ranges::find_if(field.rects, [](const auto& r) { return r.color == kBlue && r.rect.width() == 12.0f; });
        expect(hall != field.rects.end() &&
               std::abs((hall->rect.left() + 6.0f - picture.left()) / picture.width() - 320.0f / 4096.0f) < 0.01f &&
               std::abs((hall->rect.top() + 6.0f - picture.top()) / picture.height() - 440.0f / 4096.0f) < 0.01f,
               "the hall is where the map has it");

        // The walls cover as much of the picture as of the map.
        const auto walls = rts::core::map::loadMap(kData + "/maps/portfolio.tmx");
        float area = 0.0f;
        for (const auto& r : canyon.rects) if (r.color == kBlocked) area += r.rect.width() * r.rect.height();
        const float shown = area / (canyon.picture().width() * canyon.picture().height());
        const float real = static_cast<float>(walls.blockedTiles.size()) / static_cast<float>(walls.width * walls.height);
        expect(std::abs(shown - real) < real * 0.1f, "the walls: " + std::to_string(shown) + " instead of " + std::to_string(real));
        expect(std::ranges::count_if(canyon.texts, [](const auto& t) { return t.text == "2명"; }) == 2, "both maps are for two");
    }
}

int main() {
    if (!rts::core::data::DataRegistry::global().loadFromDirectory(kData)) {
        std::cerr << "[rts_lobby] FAIL: the game data does not load\n";
        return 1;
    }
    {
        const Folder folder;
        testTheList(folder);
        testChoosing(folder);
        testOddSettings(folder);
        testThePage(folder);
        testThePicture();
    }

    if (g_failures != 0) {
        std::cerr << "[rts_lobby] " << g_failures << " check(s) failed\n";
        return 1;
    }
    std::cout << "[rts_lobby] all checks passed\n";
    return 0;
}

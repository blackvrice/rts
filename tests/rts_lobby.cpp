// The lobby: the buttons of its first page, which maps it offers, how one is chosen and remembered,
// and what its pages look like.

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <map>
#include <string>
#include <thread>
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
#include "core/world/WorldRuntimeServices.hpp"
#include "game/game/GameLogicManager.hpp"
#include "game/game/GameMenu.hpp"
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
            std::vector<render::DrawIcon> icons;
            std::vector<float> volumes;  // sent to the sound
            int sounds { 0 };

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
                    // Its edges are rounded to pixels one by one.
                    if (std::abs(r.rect.width() - r.rect.height()) < 1.5f && r.rect.width() > found.width()) found = r.rect;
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
                if (const auto* icon = std::get_if<render::DrawIcon>(&item.data)) frame.icons.push_back(*icon);
                if (const auto* volume = std::get_if<render::SetVolume>(&item.data)) frame.volumes.push_back(volume->volume);
                if (std::holds_alternative<render::PlaySound>(item.data)) ++frame.sounds;
            }
            return frame;
        }
        bool click(const std::string& label) {
            const auto now = frame();
            const auto* box = now.boxOf(label);
            if (!box || box->rect.width() > m_camera.viewportSize().x * 0.65f) return false;  // the ground is no button
            m_router.dispatch(command::MouseLeftPressedCommand(Vector2D {
                (box->rect.left() + box->rect.right()) * 0.5f, (box->rect.top() + box->rect.bottom()) * 0.5f }));
            return true;
        }
        void escape() {
            m_router.dispatch(command::KeyPressedCommand(rts::core::model::Key::Escape,
                rts::core::model::Scan::Unknown, rts::core::model::KeyModifier::None, false));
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
        expect(maps.size() == 4 && maps[0].id == "canyon" && maps[1].id == "realms" && maps[2].id == "pinwheel" && maps[3].id == "field",
               "the game has four maps");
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

    // Who plays against whom, on the map for four only.
    void testModes(const Folder& folder) {
        auto& session = SessionContext::instance();
        folder.write("settings.json", "{}");
        session.useSettingsFile(folder.settings());
        session.setMatchConfig({});
        const auto alliances = [&] { return session.matchConfig().alliances; };
        {
            Lobby lobby;
            lobby.click("게임 시작");
            expect(!lobby.frame().has("모두가 적"), "nothing to choose on a map for two");
            lobby.click("바람개비 고원");
            expect(lobby.frame().has("모두가 적"), "everybody for himself at first");
            lobby.click("모두가 적");
            expect(lobby.frame().has("2 대 2"), "then two against two");
            lobby.click("2 대 2");
            expect(lobby.frame().has("1 대 1"), "then a duel");
            lobby.click("1 대 1");
            expect(lobby.frame().has("모두가 적"), "and around again");
            lobby.click("모두가 적");
            expect(UserSettings::load(folder.settings()).mode.empty() && alliances().empty(), "to look at it is not to play it");
            expect(lobby.click("시작") && lobby.started() && mapOfTheMatch() == kData + "/maps/pinwheel.tmx", "the match starts");
            expect(alliances() == std::map<int, int> { { 1, 1 }, { 2, 2 }, { 3, 1 }, { 4, 2 } }, "in teams");
        }
        session.useSettingsFile(folder.settings());
        Lobby lobby;
        lobby.click("게임 시작");
        expect(lobby.frame().chosen() == "바람개비 고원" && lobby.frame().has("2 대 2"), "the last mode is chosen again");
        lobby.click("숲과 협곡");
        lobby.click("시작");
        expect(alliances().empty() && UserSettings::load(folder.settings()).mode == "teams", "a map for two leaves it alone");
        folder.write("settings.json", R"({ "map": "pinwheel", "mode": "gone" })");
        session.useSettingsFile(folder.settings());
        Lobby other;
        other.click("게임 시작");
        expect(other.frame().has("모두가 적"), "the first mode for one that is not there");
        session.setMatchConfig({});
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
            for (const char* map : { "숲과 협곡", "바람개비 고원", "가까운 들판" }) {
                lobby.click(map);
                const auto frame = lobby.frame();
                const auto picture = frame.picture();
                expect(picture.width() >= 300.0f, at + "the picture is large enough");
                for (const auto& r : frame.rects) {
                    if (r.rect.width() == size.x) continue;
                    expect(r.rect.left() >= 0.0f && r.rect.top() >= 0.0f && r.rect.right() <= size.x && r.rect.bottom() <= size.y,
                           at + "everything is on the screen");
                    if (r.look == render::BoxLook::Panel) {
                        expect(r.rect.contains(picture.min()) && r.rect.contains(picture.max()), at + "the picture is on the panel");
                        continue;
                    }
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

    void testContinuing(const Folder& folder) {
        auto& session = SessionContext::instance();
        session.setMatchConfig({ .saveDirectory = folder.path() });
        const std::string save = session.matchConfig().quickSavePath();
        std::uint64_t hash = 0;
        const auto fieldMap = kData + "/maps/skirmish.json";
        {
            Lobby lobby;
            const auto off = lobby.frame();
            expect(lobby.click("불러오기") && !lobby.started() && !session.takeSaveToContinue(), "nothing was saved yet");
            expect(off.boxOf("불러오기") && off.boxOf("리플레이") &&
                   off.boxOf("불러오기")->color != off.boxOf("리플레이")->color, "and the button shows it");

            // A match on the map that is not the default, a while after its start.
            command::LogicCommandBus bus;
            command::LogicCommandRouter router;
            rts::core::world::GameWorld world;
            rts::core::manager::GameLogicManager logic(bus, router, world, { .mapPath = fieldMap, .recordReplay = false });
            for (int i = 0; i < 90; ++i) logic.tick(1.0f / 30.0f);
            hash = world.worldHash();
            expect(logic.saveMatch(save), "the match is saved");
            expect(lobby.click("불러오기") && !lobby.started(), "this lobby was opened before the save");
        }
        Lobby lobby;
        session.setReplayToPlay("old.json");
        expect(lobby.click("불러오기") && lobby.started() && !session.takeReplayToPlay(), "go on from the save");
        // Looks at the match, gives it up and tells whether a replay was kept.
        const auto play = [&](auto&& look) {
            command::LogicCommandBus bus;
            command::LogicCommandRouter router;
            rts::core::world::GameWorld world;
            auto config = session.matchConfig();
            rts::core::manager::GameLogicManager logic(bus, router, world, config);
            look(world);
            std::error_code ec;
            std::filesystem::remove_all(SessionContext::replaysDir(), ec);
            router.dispatch(command::SurrenderCommand {});
            logic.tick(1.0f / 30.0f);
            return !std::filesystem::is_empty(SessionContext::replaysDir());
        };
        const bool savedRecorded = play([&](const auto& world) {
            expect(world.worldHash() == hash && world.currentTick() == 90, "the match is as it was");
            const auto events = rts::core::world::saveEvents(world);
            expect(events.size() == 1 && events.front().notice == rts::core::world::SaveNotice::Loaded, "and says so");
        });
        expect(!savedRecorded, "a match from a save leaves no replay");
        const bool nextRecorded = play([&](const auto& world) {
            expect(world.currentTick() == 0 && world.worldHash() != hash, "only once: the next match is new");
        });
        expect(nextRecorded, "and recorded");

        // A file that cannot be read.
        std::ofstream(save) << "{ \"tick\": 5,";
        expect(lobby.click("불러오기") && !lobby.started() && !session.takeSaveToContinue(), "a torn save starts nothing");
        expect(lobby.frame().has("저장한 게임을 읽지 못했습니다"), "and the lobby tells");
        lobby.click("설정");
        lobby.escape();
        expect(!lobby.frame().has("저장한 게임을 읽지 못했습니다"), "until the player goes on");
        session.setSaveToContinue();  // it was torn after the click
        const bool newRecorded = play([&](const auto& world) {
            expect(world.currentTick() == 0 && !world.getElements().empty(), "then a new match begins");
        });
        expect(newRecorded, "and is recorded");
        std::filesystem::remove(save);
    }

    void testTheMenu(const Folder& folder) {
        auto& session = SessionContext::instance();
        folder.write("settings.json", R"({ "volume": 85, "map": "field" })");
        session.useSettingsFile(folder.settings());
        session.setMatchConfig({ .saveDirectory = folder.path() });
        Lobby lobby;
        for (const char* page : { "게임 시작", "리플레이", "설정" }) {
            lobby.click(page);
            expect(!lobby.frame().has("게임 종료"), std::string(page) + " opens a page");
            lobby.escape();
            expect(lobby.frame().has("게임 종료") && !lobby.started(), std::string(page) + ": Esc goes back");
            lobby.click(page);
            expect(lobby.click("뒤로") && lobby.frame().has("게임 종료"), std::string(page) + ": so does the button");
        }

        lobby.click("설정");
        auto frame = lobby.frame();
        expect(frame.has("소리 크기 85%") && frame.volumes.empty() && frame.sounds == 0, "the volume as it was");
        lobby.click("크게");
        frame = lobby.frame();
        expect(frame.has("소리 크기 95%") && frame.volumes == std::vector { 95.0f } && frame.sounds == 1, "louder, and heard");
        expect(lobby.frame().volumes.empty(), "said once");
        lobby.click("크게");
        lobby.click("크게");
        expect(lobby.frame().has("소리 크기 100%"), "no louder than that");
        for (int i = 0; i < 12; ++i) lobby.click("작게");
        expect(lobby.frame().has("소리 크기 0%"), "down to nothing");
        const auto kept = UserSettings::load(folder.settings());
        expect(kept.volume == 0 && kept.map == "field", "kept in the file, next to the map");

        for (const Vector2D size : { Vector2D { 1280.0f, 720.0f }, { 1920.0f, 1080.0f }, { 3840.0f, 2160.0f } }) {
            Lobby other(size);
            const std::string at = std::to_string(static_cast<int>(size.x)) + ": ";
            for (const char* page : { "", "설정" }) {
                if (*page) other.click(page);
                const auto now = other.frame();
                for (std::size_t i = 0; i < now.texts.size(); ++i) {
                    const auto& text = now.texts[i];
                    const float bottom = text.pos.y + static_cast<float>(text.size) * 1.3f;
                    expect(text.pos.y >= 0.0f && bottom <= size.y, at + text.text + " is on the screen");
                    for (std::size_t k = 0; k < i; ++k) {
                        const auto& above = now.texts[k];
                        if (std::abs(above.pos.x - text.pos.x) > 1.0f) continue;
                        expect(bottom <= above.pos.y || above.pos.y + static_cast<float>(above.size) * 1.3f <= text.pos.y,
                               at + text.text + " and " + above.text + " are apart");
                    }
                }
                for (std::size_t i = 1; i < now.rects.size(); ++i) {
                    for (const auto& text : now.texts) {
                        const float bottom = text.pos.y + static_cast<float>(text.size) * 1.3f;
                        const auto& r = now.rects[i].rect;
                        expect(r.contains(text.pos) || bottom <= r.top() || text.pos.y >= r.bottom() ||
                               text.pos.x < r.left() || text.pos.x > r.right(), at + text.text + " is off the other buttons");
                    }
                }
            }
        }

        // Last: nothing takes it back.
        expect(!session.exitRequested(), "nobody asked to leave");
        lobby.escape();
        lobby.click("게임 종료");
        expect(session.exitRequested() && !lobby.started(), "the game ends");
    }

    // The land goes on moving while the page is open.
    void testTheLandMoves() {
        Lobby lobby({ 1920.0f, 1080.0f });
        const auto fire = [&] {
            const auto frame = lobby.frame();
            const auto it = std::ranges::find(frame.icons, "lobby.background.fire", &render::DrawIcon::spriteKey);
            return it == frame.icons.end() ? -1 : it->frame;
        };
        const int first = fire();
        bool moved = false;
        for (int i = 0; i < 100 && !moved; ++i) {
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
            moved = fire() != first;
        }
        expect(first >= 0 && moved, "the fire flickers");
    }

    // All pages are drawn with the pictures of the HUD.
    void testTheLook(const Folder& folder) {
        using render::BoxLook;
        auto& session = SessionContext::instance();
        session.useSettingsFile(folder.settings());
        session.setMatchConfig({});
        for (const Vector2D& size : { Vector2D { 1920.0f, 1080.0f }, Vector2D { 1280.0f, 720.0f }, Vector2D { 3840.0f, 2160.0f },
                                       Vector2D { 1024.0f, 768.0f }, Vector2D { 2560.0f, 1080.0f } }) {
            Lobby lobby(size);
            auto menu = lobby.frame();
            const auto land = std::ranges::find(menu.icons, "lobby.background", &render::DrawIcon::spriteKey);
            expect(land != menu.icons.end() && rts::core::data::DataRegistry::global().sprite("lobby.background"), "the land behind the menu");
            if (land == menu.icons.end()) return;
            expect(land->rect.left() <= 0.0f && land->rect.top() <= 0.0f && land->rect.right() >= size.x && land->rect.bottom() >= size.y &&
                   std::abs(land->rect.width() / land->rect.height() - 16.0f / 9.0f) < 0.01f, "it covers the screen and keeps its shape");
            const Rect whole = land->rect;
            menu.icons.erase(land);
            for (const std::string part : { "tree", "river", "flags", "fire" }) {
                const auto moving = std::ranges::find(menu.icons, "lobby.background." + part, &render::DrawIcon::spriteKey);
                const auto* clip = rts::core::data::DataRegistry::global().sprite("lobby.background." + part);
                expect(moving != menu.icons.end() && clip, part + " moves in the land");
                if (moving == menu.icons.end() || !clip) return;
                expect(clip->frameCount > 1 && clip->fps > 0.0f && moving->frame >= 0 && moving->frame < clip->frameCount &&
                       std::filesystem::exists(kData + "/../" + clip->texture.substr(6)), part + " has frames");
                // Laid over the very dots it was made from.
                const float dot = whole.width() / 640.0f;
                expect(std::abs(moving->rect.left() - whole.left() + clip->anchorX * dot) <= 1.0f &&
                       std::abs(moving->rect.top() - whole.top() + clip->anchorY * dot) <= 1.0f &&
                       std::abs(moving->rect.width() - static_cast<float>(clip->sourceW) * dot) <= 1.0f &&
                       std::abs(moving->rect.height() - static_cast<float>(clip->sourceH) * dot) <= 1.0f, part + " is in its place");
                menu.icons.erase(moving);
            }
            const auto title = std::ranges::find(menu.icons, "lobby.title", &render::DrawIcon::spriteKey);
            expect(title != menu.icons.end(), "the name of the game is a picture");
            if (title == menu.icons.end()) return;
            const auto below = std::ranges::find(menu.texts, "실시간 전략 게임", &render::DrawText::text);
            expect(title->rect.left() >= 0.0f && title->rect.top() >= 0.0f && title->rect.right() <= size.x &&
                   below != menu.texts.end() && title->rect.bottom() <= below->pos.y, "it is on the screen, over the subtitle");
            const auto* logo = rts::core::data::DataRegistry::global().sprite("lobby.title");
            expect(logo && std::filesystem::exists(kData + "/../" + logo->texture.substr(6)) &&
                   std::abs(title->rect.width() / title->rect.height() - 188.0f / 48.0f) < 0.03f, "it has a file and keeps its shape");
            menu.icons.erase(title);
            expect(!menu.has("종족 전쟁") && menu.icons.size() == 5, "the name is there once, and a picture on every button");
            for (const auto& icon : menu.icons) {
                const auto* clip = rts::core::data::DataRegistry::global().sprite(icon.spriteKey);
                expect(clip && clip->texture.starts_with("../../") && std::filesystem::exists(kData + "/../" + clip->texture.substr(6)),
                       icon.spriteKey + " has a file");
                const auto button = std::ranges::find_if(menu.rects, [&](const auto& r) {
                    return r.look != BoxLook::Panel && r.rect.contains(icon.rect.min()) && r.rect.contains(icon.rect.max()) &&
                           r.look != BoxLook::Plain; });
                expect(button != menu.rects.end() && icon.dimmed == (button->look == BoxLook::ButtonOff), icon.spriteKey + " is on its button");
            }
            lobby.click("설정");
            const auto settings = lobby.frame();
            lobby.escape();
            lobby.click("리플레이");
            const auto replays = lobby.frame();
            lobby.escape();
            lobby.click("게임 시작");
            const auto maps = lobby.frame();
            expect(std::ranges::count(maps.rects, BoxLook::ButtonChosen, &render::DrawRect::look) == 1, "one map is marked");
            for (const Lobby::Frame* frame : std::initializer_list<const Lobby::Frame*> { &menu, &settings, &replays, &maps }) {
                const auto panel = std::ranges::find(frame->rects, BoxLook::Panel, &render::DrawRect::look);
                expect(panel != frame->rects.end(), "a panel under the buttons");
                if (panel == frame->rects.end()) continue;
                expect(panel->rect.top() >= 0.0f && panel->rect.bottom() <= size.y, "the panel is on the screen");
                expect(std::ranges::all_of(frame->rects, [&](const auto& r) {
                    return r.look == BoxLook::Plain || (panel->rect.contains(r.rect.min()) && r.rect.max().y <= panel->rect.bottom()); }),
                       "all buttons are on the panel");
            }
        }
        // The menu of a match takes the picture that has the key of the text.
        using rts::core::manager::GameMenu;
        for (const auto match : { GameMenu::Match::Playing, GameMenu::Match::Decided, GameMenu::Match::Replay }) {
            GameMenu menu;
            menu.open();
            const auto view = menu.view(match, { 1920.0f, 1080.0f }, {}, {});
            expect(!view.buttons.empty() && std::ranges::none_of(view.buttons, [](const auto& b) { return b.iconKey.empty(); }),
                   "every button of the first page has a picture");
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
        constexpr std::uint32_t kBlocked = 0x3C7F93FFu, kGold = 0xFFD54AFFu, kMana = 0xA66BE8FFu, kBlue = 0x5AB4FFFFu, kRed = 0xFF6B5EFFu;
        expect(count(canyon, kBlocked) > 20 && count(field, kBlocked) == 0, "only the canyon has walls");
        const auto map = rts::core::map::loadMap(kData + "/maps/skirmish.json");
        const auto gold = std::ranges::count(map.resources, rts::core::model::ResourceNode::ResourceType::Gold,
                                             &rts::core::map::MapData::ResourceSpawn::type);
        expect(count(field, kGold) == gold && count(field, kMana) == static_cast<std::ptrdiff_t>(map.resources.size()) - gold,
               "gold and mana");
        expect(count(field, kBlue) == 2 && count(field, kRed) == 2, "the buildings of both players");

        // The player's hall is at 576, 640 of 4096.
        const auto picture = field.picture();
        const auto hall = std::ranges::find_if(field.rects, [](const auto& r) { return r.color == kBlue && r.rect.width() == 12.0f; });
        expect(hall != field.rects.end() &&
               std::abs((hall->rect.left() + 6.0f - picture.left()) / picture.width() - 576.0f / 4096.0f) < 0.01f &&
               std::abs((hall->rect.top() + 6.0f - picture.top()) / picture.height() - 640.0f / 4096.0f) < 0.01f,
               "the hall is where the map has it");

        // The walls cover as much of the picture as of the map.
        const auto walls = rts::core::map::loadMap(kData + "/maps/portfolio.tmx");
        float area = 0.0f;
        for (const auto& r : canyon.rects) if (r.color == kBlocked) area += r.rect.width() * r.rect.height();
        const float shown = area / (canyon.picture().width() * canyon.picture().height());
        const float real = static_cast<float>(walls.blockedTiles.size()) / static_cast<float>(walls.width * walls.height);
        expect(std::abs(shown - real) < real * 0.1f, "the walls: " + std::to_string(shown) + " instead of " + std::to_string(real));
        expect(std::ranges::count_if(canyon.texts, [](const auto& t) { return t.text == "2명"; }) == 3 &&
               std::ranges::count_if(canyon.texts, [](const auto& t) { return t.text == "4명"; }) == 1, "three maps for two, one for four");
    }

    // However large the UI is, every replay of the list can be seen and played.
    void testReplays(const Folder& folder) {
        auto& session = SessionContext::instance();
        session.useSettingsFile(folder.settings());
        const std::filesystem::path replays { SessionContext::replaysDir() };
        std::filesystem::remove_all(replays);  // what the matches before have left
        std::filesystem::create_directories(replays);
        for (int i = 10; i < 22; ++i) std::ofstream(replays / ("match_" + std::to_string(i) + ".json")) << "{}";
        for (const Vector2D size : { Vector2D { 1280.0f, 720.0f }, Vector2D { 1920.0f, 1080.0f }, Vector2D { 3840.0f, 2160.0f } }) {
            for (const int percent : { 80, 100, 150 }) {
                const std::string at = std::to_string(static_cast<int>(size.y)) + " at " + std::to_string(percent) + "%: ";
                auto settings = session.settings();
                settings.uiPercent = percent;
                session.changeSettings(settings);
                Lobby lobby { size };
                lobby.click("리플레이");
                const auto frame = lobby.frame();
                const auto* back = frame.boxOf("뒤로");
                expect(back, at + "there is a way back");
                float above = 0.0f;
                for (int i = 21; i >= 12; --i) {
                    const auto* row = frame.boxOf("match_" + std::to_string(i));
                    expect(row && back && row->rect.width() < size.x && row->rect.top() > above && row->rect.bottom() <= back->rect.top(),
                           at + "replay " + std::to_string(i) + " has its own place above the way back");
                    if (row) above = row->rect.bottom();
                }
                expect(!frame.has("match_11"), at + "the ten newest");
                expect(lobby.click("match_12") && lobby.started(), at + "the last one plays");
                const auto played = session.takeReplayToPlay();
                expect(played && std::filesystem::path(*played).stem() == "match_12", at + "and not another");
            }
        }
        std::filesystem::remove_all(replays);
        session.changeSettings({});
    }
}

int main() {
    if (!rts::core::data::DataRegistry::global().loadFromDirectory(kData)) {
        std::cerr << "[rts_lobby] FAIL: the game data does not load\n";
        return 1;
    }
    {
        const Folder folder;
        _putenv_s("LOCALAPPDATA", folder.path().c_str());  // the player's own replays stay out of reach
        testTheList(folder);
        testChoosing(folder);
        testOddSettings(folder);
        testModes(folder);
        testThePage(folder);
        testThePicture();
        testTheLandMoves();
        testTheLook(folder);
        testContinuing(folder);
        testTheMenu(folder);
        testReplays(folder);
    }

    if (g_failures != 0) {
        std::cerr << "[rts_lobby] " << g_failures << " check(s) failed\n";
        return 1;
    }
    std::cout << "[rts_lobby] all checks passed\n";
    return 0;
}

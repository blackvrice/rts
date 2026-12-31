//
// Created by black on 25. 12. 25..
//
#pragma once

#include <chrono>
#include <cstddef>
#include <optional>
#include <string>
#include <vector>

#include <core/manager/IUIManager.hpp>

#include "core/model/Rect.hpp"
#include "core/model/Vector2D.hpp"
#include "core/type/TypeId.hpp"
#include "game/lobby/MapChooser.hpp"

namespace rts::core::manager {
    class CameraManager;

    // Main-menu / lobby screen: a title and clickable buttons rendered straight to
    // the RenderQueue. A button click pushes a SceneChangeCommand on the logic bus,
    // which the SceneManager applies on the main thread. Before a match the player
    // chooses its map and the races (MapChooser). Another view lists the
    // replays saved under AppData; clicking one hands it to the next Game scene.
    // The races chosen here go into SessionContext's match config, which outlives the scene.
    class LobbyUIManager : public IUIManager {
    public:
        LobbyUIManager(command::UICommandRouter&, command::LogicCommandBus&,
                       core::render::RenderQueue&, CameraManager& camera);

        void update() override;
        void render() override;
        void syncWithWorld() override;

        // The buttons of the first page.
        enum class Choice { Start, Continue, Replays, Settings, Exit };

    private:
        enum class View { Menu, Maps, Replays, Settings };
        // Whose race a button changes. The computer's goes for all computer players of the map.
        enum class Side { Player, Computer };

        struct MenuButton {
            core::model::Rect rect;
            std::string label;
            std::string scene;       // SceneChangeCommand target ("game"), empty = none
            std::string replayPath;  // full path when this row plays a replay
            int textSize { 34 };
        };

        // The pages are laid out in units of the design (core/ui/HudMetrics.hpp) and made larger at the end.
        float scale() const;
        core::model::Vector2D screen() const;
        core::model::Rect menuRect(std::size_t row) const;  // from the top
        std::optional<Choice> menuChoiceAt(const core::model::Vector2D& point) const;
        core::model::Rect settingButton(float row, bool second) const;  // on the settings page
        MenuButton backButton() const;     // returns to the menu from the other pages
        // Buttons for each saved replay (one row per file, most recent first).
        std::vector<MenuButton> replayListButtons() const;
        // Rescans the AppData replay folder into m_replayFiles.
        void refreshReplayList();

        static core::type::TypeId& chosenRace(Side side);
        static void takeNextRace(Side side);
        static std::string raceLabel(Side side);

        void openMenu();
        void choose(Choice choice);
        void changeVolume(int by);
        void startMatch();  // on the map of the match config

        void renderBackground();
        void renderMenu();
        void renderReplays();
        void renderSettings();
        void drawPanel(const core::model::Rect& rect);
        // The icon is a key of data/animations.json; none if it is empty.
        void drawButton(const core::model::Rect& rect, const std::string& label, bool enabled = true,
                        const std::string& icon = {});

        CameraManager& m_camera;
        core::model::Vector2D m_mouse {};
        std::chrono::steady_clock::time_point m_openedAt { std::chrono::steady_clock::now() };  // the land moves from then on
        View m_view { View::Menu };
        bool m_hasSave { false };        // there is something to go on from
        bool m_volumeChanged { false };  // tell the sound in the next frame
        std::string m_notice;            // why a button of the menu did nothing
        MapChooser m_maps;
        std::vector<std::string> m_replayFiles;  // full paths, sorted newest first
    };
}

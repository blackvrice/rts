//
// Created by black on 25. 12. 25..
//

#pragma once

#include <core/manager/IUIManager.hpp>
#include "core/type/TypeId.hpp"
#include "core/model/Key.hpp"
#include "core/model/Vector2D.hpp"
#include "core/sim/GameSpeed.hpp"
#include "core/sim/SimClock.hpp"
#include "game/game/AttackAlerts.hpp"
#include "game/game/GameMenu.hpp"

#include <chrono>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace rts::core::model {
    class IElement;
    class IGameElement;
    class Building;
    class Unit;
}

namespace rts::core::command {
    class GameplayInputCommand;
    class KeyPressedCommand;
}

namespace rts::core::render {
    struct TerrainGrid;
    struct UpdateHudSelection;
}

namespace rts::core::ui {
    class IUIElement;
}

namespace rts::core::viewmodel {
    class IViewModel;
}

namespace rts::core::world {
    class GameWorld;
    struct OrderRefusal;
}

namespace rts::core::manager {
    class CameraManager;

    class GameUIManager : public IUIManager {
    public:
        GameUIManager(command::UICommandRouter &router, command::LogicCommandBus &logicBus,
                      core::render::RenderQueue &render_queue, core::world::GameWorld &world,
                      CameraManager &camera);
        ~GameUIManager() override;

        void update() override;

        bool hasViewModelFor(const std::shared_ptr<core::model::IElement>& element) const;

        void render() override;

        void syncWithWorld() override;
    private:
        enum class WorldOrderMode {
            Move,
            Attack,
            AttackMove,
            Patrol,
            Gather,
            Build,
            Repair,
            Descend,
            Ability
        };

        // The left button gives the armed order (M, A, B, an ability...) to the selection there. False when
        // nothing is armed or nobody could take it, and the click selects as usual.
        bool giveArmedOrder(const core::model::Vector2D& worldPos);
        // The right button and Esc put it away. False when nothing is armed.
        bool cancelArmedOrder();
        void issueWorldOrderAtWorld(const core::model::Vector2D& worldPos);
        void handleGameplayInput(const command::GameplayInputCommand& cmd);
        void handleKeyPressed(const command::KeyPressedCommand& cmd);
        // Keys that only move the view. They work whenever the menu is closed.
        bool handleViewKey(core::model::Key key);
        // Takes turns among the idle workers and shows the chosen one.
        void selectNextIdleWorker();
        // Backs out of one thing at a time: the menu's page, an armed order, the build
        // submenu. With nothing left to back out of it opens the menu.
        void handleEscape();
        void choose(GameMenu::Choice choice);
        void changeVolume(int by);
        void changeSpeed(int percent);

        // Whether the player can give orders now: not after the match, in a replay or in a pause.
        bool canOrder() const;
        bool isPaused() const { return m_pausedByKey || m_menu.isOpen(); }
        // Tells the simulation when isPaused() has changed.
        void syncPause();
        void endPause();
        GameMenu::Match menuMatch() const;
        // Uses the ability at once, or arms it when it needs a target. Says why if nobody can now.
        void chooseAbility(core::type::TypeId ability);
        // How far the armed ability reaches, and what it would do at the cursor. Needs a read lock.
        void renderAbilityAim();
        using OwnUnits = std::vector<std::weak_ptr<core::model::IGameElement>>;
        // Needs a read lock, like all of those below.
        OwnUnits selectedOwnUnits() const;
        OwnUnits selectedOwnBuildings() const;
        // What is on the unit and for how long, to go behind what it does.
        static std::string effectsText(const core::model::Unit& unit);
        void showAbilities(core::render::UpdateHudSelection& selection, const OwnUnits& own);
        // What the buildings work on, what is under way first and then place by place.
        void showTrainQueue(core::render::UpdateHudSelection& selection,
                            const std::vector<std::shared_ptr<core::model::Building>>& producers) const;
        // One button for the next step of every line that the building researches.
        void showResearch(core::render::UpdateHudSelection& selection, const core::model::Building& building) const;
        // The zones, what is about to strike or arrive, and the rings around those with an effect.
        void renderWarnings();
        // Whether the player has sight of the place now.
        bool isSeen(const core::model::Vector2D& worldPos) const;
        // Around the spot where pacts come: about as wide as ten soldiers standing together.
        static constexpr float kRiftRadius = 72.0f;
        // One page of the worker's build submenu. Nothing happens without a worker.
        void openBuildMenu(bool research);
        // B and V open the pages, and on an open one every letter stands for a building. Whether it took the key.
        bool handleBuildKey(core::model::Key key, bool repeated);
        // Arms placement of the building and closes the submenu, or says why it cannot be built now.
        void armBuildPlacement(core::type::TypeId building);
        struct BuildSite {
            core::model::Vector2D center;
            bool free { false };  // and the worker can walk there
        };
        // Needs a read lock, like the picture of the armed building at the cursor.
        BuildSite buildSiteAt(const core::model::Vector2D& worldPos) const;
        void renderBuildSite();
        // Shows a line of text for a while. A problem also makes a sound.
        void showNotice(std::string text, bool problem, bool important = false);
        void renderNotice();
        // Sounds the alarm for the player's units and buildings hit out of view.
        void renderAttackAlarm();
        // Whether the player can see the place now, on the part of the screen above the console.
        bool isInView(const core::model::Vector2D& worldPos) const;
        void centerCameraOn(const core::model::Vector2D& worldPos);
        struct ShownRally {
            core::model::Vector2D from;
            core::model::Vector2D to;
        };
        // Where the player's selected buildings send what they train. Needs a read lock.
        std::vector<ShownRally> shownRallies() const;
        // The speed for the pictures, and a sign while the match does not run at its normal speed.
        void renderSpeed();
        GameMenu::Settings menuSettings() const;
        float hudScale() const;
        void renderMenu();
        void syncTerrain();

        std::vector<int> unitElement;
        std::vector<std::unique_ptr<core::ui::IUIElement>> m_elements;
        std::vector<std::shared_ptr<core::viewmodel::IViewModel>> m_viewModels;
        // Copy of the blocked tiles for the renderer, rebuilt only when the world's terrainRevision moves.
        std::shared_ptr<const core::render::TerrainGrid> m_terrain;
        std::uint64_t m_terrainRevision { 0 };
        core::world::GameWorld& m_world;
        CameraManager& m_camera;
        WorldOrderMode m_worldOrderMode { WorldOrderMode::Attack };
        bool m_autoRepairs { false };  // of the selected building, for the button that changes it
        // Building armed for placement, chosen from the worker build submenu.
        core::type::TypeId m_pendingBuilding {};
        core::type::TypeId m_pendingAbility {};
        // On the buttons of this frame, for their keys and the switch.
        std::vector<std::pair<core::type::TypeId, bool>> m_shownAbilities;
        bool m_shift { false };
        bool m_ctrl { false };
        // Select-all-of-type request for the next release (ctrl held or double-click).
        bool m_selectSameType { false };
        std::chrono::steady_clock::time_point m_lastClickTime {};
        core::model::Vector2D m_lastClickPos {};
        std::optional<core::model::Vector2D> m_cursor;  // anywhere on the screen
        core::model::Vector2D m_mousePos {};            // the last place in the world it was over
        bool m_hasMousePos { false };
        std::optional<std::uint32_t> m_lastIdleWorker;  // entity index of selectNextIdleWorker's last choice
        bool m_isDragging { false };
        bool m_minimapOrdered { false };    // by the press that the drag on the minimap began with
        bool m_showDebugOverlay { false };  // F3 toggles tick/world-hash readout
        bool m_cameraCentered { false };    // one-time center on the player's base at match start
        std::uint64_t m_lastFeedbackSerial { 0 };
        std::uint64_t m_lastRefusalSerial { 0 };
        std::string m_notice;
        bool m_noticeImportant { false };
        std::chrono::steady_clock::time_point m_noticeUntil {};
        bool m_noticeSoundPending { false };
        std::uint64_t m_lastSaveSerial { 0 };
        std::uint64_t m_lastAttackSerial { 0 };
        core::sim::TickCount m_attackTick { 0 };  // of the last look at the attacks
        AttackAlerts m_attackAlerts;

        GameMenu m_menu;
        bool m_buildMenuOpen { false };  // the worker's build submenu in the command card
        bool m_buildMenuResearch { false };  // its second page
        bool m_pausedByKey { false };
        bool m_pauseSent { false };      // what the simulation was told last
        int m_speedPercent { core::sim::kNormalSpeed };
        bool m_volumeChanged { true };   // the audio has yet to hear of the volume

        // ── 틱 간 보간용 시계 (docs/02-ARCHITECTURE.md 7.1) ─────────────────
        // 벽시계는 **표현 계층에서만** 읽는다. 시뮬레이션은 kFixedDeltaSeconds 만
        // 쓰며, 여기서 만든 값은 시뮬레이션으로 되돌아가지 않는다.
        core::sim::TickCount m_lastSeenTick { 0 };
        std::chrono::steady_clock::time_point m_lastTickSeenAt {};
        bool m_tickClockSeeded { false };
        bool m_pausedSinceTick { false };  // the time since the last tick says nothing about its length
        // 가장자리 스크롤을 주사율과 무관하게 만드는 직전 프레임 시각과, 아직 옮기지 못한 1px 미만 이동량.
        std::chrono::steady_clock::time_point m_lastFrameAt {};
        core::model::Vector2D m_scrollRemainder {};
        // 관측된 틱 간격. 고정값이 아니라 측정값을 쓰는 이유는 게임 속도 설정이
        // 틱 간격을 바꾸기 때문이다 (7.2) — dt 는 영원히 고정이고 간격만 변한다.
        float m_measuredTickSeconds { core::sim::kFixedDeltaSeconds };
        // 이번 프레임의 보간 계수. update() 가 계산해 ViewModel 에 넘긴다.
        float tickAlphaNow(std::chrono::steady_clock::time_point now) const;
    };
}

//
// Created by black on 25. 12. 25..
//

#pragma once
#include <cstdint>
#include <map>
#include <string>
#include <vector>

#include "core/app/MatchConfig.hpp"
#include "core/manager/ILogicManager.hpp"
#include "core/replay/ReplayLog.hpp"
#include "core/world/WorldRuntimeServices.hpp"
#include "game/game/systems/AiController.hpp"
#include "game/game/systems/CollisionSystem.hpp"
#include "game/game/systems/AuraSystem.hpp"
#include "game/game/systems/CombatSystem.hpp"
#include "game/game/systems/ControlGroupSystem.hpp"
#include "game/game/systems/EconomySystem.hpp"
#include "game/game/systems/FeedbackSystem.hpp"
#include "game/game/systems/MovementSystem.hpp"
#include "game/game/systems/ProductionSystem.hpp"
#include "game/game/systems/SelectionSystem.hpp"
#include "game/game/systems/UnitOrderSystem.hpp"

namespace rts::core::world {
    class GameWorld;
}

namespace rts::core::map {
    struct MapData;
}

namespace rts::core::manager {
    // Owns one match's simulation: routes LogicCommands to the gameplay systems,
    // runs the fixed per-tick system order, and handles match lifecycle
    // (setup/restart), save/load, and replay record/playback. Gameplay rules live
    // in the systems under game/game/systems; this class only coordinates them.
    class GameLogicManager final : public ILogicManager {
    public:
        GameLogicManager(command::LogicCommandBus &bus,
                         command::LogicCommandRouter &router,
                        core::world::GameWorld &world,
                        core::app::MatchConfig config = {}
                         );

        const core::app::MatchConfig& matchConfig() const noexcept { return m_config; }

        void update() override;

        void tick(float dt) override;
        int speedPercent() const override { return m_speedPercent; }

        // ── Headless / tooling ──────────────────────────────────────────────
        // tests/rts_sim_check.cpp (결정론 회귀 하네스이자 미래의 워크샵 맵 검증
        // 도구)를 위한 진입점. 게임 자체는 현재 맵을 재시작할 뿐이지만, 도구는
        // 맵을 골라 로드하고 임의 시점의 스냅샷을 만들 수 있어야 한다.
        // 아래 함수들은 월드 락을 내부에서 잡는다 — 호출 시 락을 들고 있지 말 것
        // (tick / restartMatch 와 같은 규약).
        void loadMatch(const std::string& mapPath);      // 맵을 지정해 한 판을 새로 구성
        bool saveMatch(const std::string& path);         // JSON 스냅샷 저장
        bool loadMatchFrom(const std::string& path);     // 스냅샷 복원
        void playReplay(const std::string& path);        // 리플레이 파일 재생
        void startRecording();                           // 현재 매치를 tick 0부터 기록
        // 기록 중인 명령 스트림을 파일로 쓴다 (AppData 자동 저장과 무관).
        bool saveReplayTo(const std::string& path) const { return m_replay.save(path); }

    private:
        void registerCommandHandlers();
        // Registers an order. The handler runs under the write lock while the match is on, with
        // the selected elements of the local player only; without any the order is dropped.
        template <typename Command, typename Handler>
        void onOrder(Handler handler);
        bool inputLocked() const;

        // Match lifecycle
        void setupInitialWorld(const std::string& mapPath);  // spawns map data (caller holds the lock)
        void restartMatch();       // resets the world and repopulates the starting position
        // Clears systems and per-match state before the world is rebuilt (restart/load).
        void resetMatchState();
        // Player slots for a new match: MatchConfig::players when given, plus every
        // player id the map uses (local = Human, others = AI, FFA alliances).
        std::vector<model::PlayerSlot> buildPlayerSlots(const map::MapData& map) const;
        // The race every player of the match has, for a replay or a restart to start with.
        std::map<int, type::TypeId> matchRaces() const;
        // Keeps who is allied with whom and which places of the map are empty, for the same reason.
        void rememberAlliances(const map::MapData& map);
        // One AiController per AI-controlled slot, in slot-id order.
        void createAiControllers();
        // Save / load the live match to a JSON snapshot (tick, economy, every
        // unit/building/resource's major state). Saving returns false on I/O failure, loading says how it went.
        bool saveGame(const std::string& path);
        world::SaveNotice loadGame(const std::string& path);
        // Loads the quick-save slot and tells the player how it went.
        bool loadQuickSave();
        // Quick-save slot and F6/F7 replay slot inside MatchConfig::saveDirectory
        // (default <data>/saves).
        std::string saveDirectory() const;
        std::string quickSavePath() const;
        static std::string defaultMapPath();

        // Replay control. Recording taps every player command (stamped with the tick
        // it applies on); playback restarts the match and re-dispatches that stream.
        enum class ReplayMode { Off, Record, Play };
        std::string replayPath() const;
        void toggleRecording();   // start recording, or stop and write the replay file
        void startReplay();       // load the replay, reset to the start, and play it back
        void startReplayFrom(const std::string& path);  // play a specific replay file
        // Switches to playback of an already loaded replay (restarts on its map).
        void beginPlayback();
        // Begins recording the current (already set up) match from tick 0.
        void beginRecording();
        // Saves the recorded replay to AppData with a timestamped name (once per match).
        void saveReplayToAppData();
        // Gate + record a live player command: returns false when it should be ignored
        // (live input during playback or a pause), records it while in Record mode.
        bool acceptPlayerCommand(const command::LogicCommand& cmd);
        // Re-dispatches the recorded commands stamped for a tick (playback).
        void applyReplayCommands(std::uint64_t tick);
        // Records (Record) or verifies (Play) the periodic WorldHash checkpoint and
        // freezes playback on its final tick.
        void updateReplayCheckpoint();

        core::world::GameWorld& m_world;
        // Rules for this match (map, AI mode, replay recording). Replay playback
        // and save loading overwrite the AI mode with the recorded value.
        core::app::MatchConfig m_config;

        // Systems, in dependency order (UnitOrderSystem keeps references to
        // movement and economy, so those are declared first).
        SelectionSystem m_selection;
        ControlGroupSystem m_controlGroups;
        CollisionSystem m_collision;
        MovementSystem m_movement;
        EconomySystem m_economy;
        ProductionSystem m_production;
        AuraSystem m_auras;
        CombatSystem m_combat;
        UnitOrderSystem m_orders { m_movement, m_economy };
        std::vector<AiController> m_ais;  // one per AI slot, slot-id order
        FeedbackSystem m_feedback;

        // Replay: command stream + mode. m_applyingReplay is set only while the tick
        // re-dispatches recorded commands, so the gate lets them through.
        core::replay::ReplayLog m_replay;
        std::string m_currentMapPath;
        ReplayMode m_replayMode { ReplayMode::Off };
        bool m_applyingReplay { false };
        bool m_replaySaved { false };  // guards one auto-save per recorded match
        // Set when a playback reaches the end of the recorded stream: the simulation
        // is frozen on its final frame (no advance/AI) and input stays locked so the
        // finished replay never silently turns into a live, controllable match.
        bool m_simFrozen { false };
        // The player stopped the match. Not part of the match itself: neither a save nor a
        // replay knows about it, and a restart or a load leaves it alone.
        bool m_paused { false };
        int m_speedPercent { sim::kNormalSpeed };  // stays for the next match of this scene
    };
} // namespace rts::manager

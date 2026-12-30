#pragma once

#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

#include "core/command/LogicCommand.hpp"
#include "core/sim/SimVersion.hpp"
#include "core/type/TypeId.hpp"

namespace rts::core::replay {
    // One recorded player command, stamped with the simulation tick it applied on.
    struct ReplayEntry {
        std::uint64_t tick { 0 };
        nlohmann::json cmd;  // { "t": <type>, ...fields }
    };

    // A recorded match: the initial scenario, the player command stream and
    // per-tick world-hash checkpoints used to detect replay divergence.
    class ReplayLog {
    public:
        void clear();
        void setMapPath(const std::string& path) { m_mapPath = path; }
        const std::string& mapPath() const noexcept { return m_mapPath; }
        // Match rule recorded with the stream so playback runs the same enemy AI
        // mode. Replays written before this field existed load as false.
        void setEnemyAiPassive(bool passive) { m_enemyAiPassive = passive; }
        bool enemyAiPassive() const noexcept { return m_enemyAiPassive; }
        // Race per player id. Empty in replays from before there were races.
        void setRaces(std::map<int, type::TypeId> races) { m_races = std::move(races); }
        const std::map<int, type::TypeId>& races() const noexcept { return m_races; }
        // MatchConfig::alliances. Empty in replays from before the lobby offered them.
        void setAlliances(std::map<int, int> alliances) { m_alliances = std::move(alliances); }
        const std::map<int, int>& alliances() const noexcept { return m_alliances; }
        void setMetadata(std::string result, std::uint64_t durationTicks);

        // 이 리플레이가 기록된 시뮬레이션 규칙 버전. 새 리플레이는 항상 현재
        // 버전으로 시작하고, 파일에 버전이 없으면 kUnversionedSim 으로 읽힌다.
        std::uint32_t simVersion() const noexcept { return m_simVersion; }
        // 지금 실행 중인 규칙으로 기록된 리플레이인가. false 면 divergence 는
        // 버그가 아니라 규칙 차이일 수 있다. docs/03-DETERMINISM.md 6장
        bool recordedWithCurrentRules() const noexcept {
            return m_simVersion == sim::kSimVersion;
        }
        const std::string& result() const noexcept { return m_result; }
        std::uint64_t durationTicks() const noexcept { return m_durationTicks; }

        void record(std::uint64_t tick, nlohmann::json cmd);
        void checkpoint(std::uint64_t tick, std::uint64_t hash);

        // Commands recorded for exactly this tick (in record order).
        std::vector<const ReplayEntry*> commandsForTick(std::uint64_t tick) const;
        // Recorded hash for a tick, if any (for divergence comparison).
        std::optional<std::uint64_t> hashForTick(std::uint64_t tick) const;

        std::uint64_t lastTick() const noexcept { return m_lastTick; }
        bool empty() const noexcept { return m_entries.empty(); }

        bool save(const std::string& path) const;
        bool load(const std::string& path);

    private:
        std::string m_mapPath;
        std::uint32_t m_simVersion { sim::kSimVersion };
        bool m_enemyAiPassive { false };
        std::map<int, type::TypeId> m_races;
        std::map<int, int> m_alliances;
        std::string m_result { "in_progress" };
        std::vector<ReplayEntry> m_entries;
        std::vector<std::pair<std::uint64_t, std::uint64_t>> m_checkpoints;
        std::uint64_t m_lastTick { 0 };
        std::uint64_t m_durationTicks { 0 };
    };

    // Command <-> JSON for the recordable player-order commands. serialize returns
    // nullopt for command types that are not part of the replay stream.
    std::optional<nlohmann::json> serializeLogicCommand(const command::LogicCommand& cmd);
    command::LogicCommandPtr deserializeLogicCommand(const nlohmann::json& j);
}

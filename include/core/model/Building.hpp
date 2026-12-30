#pragma once
#include <deque>
#include <functional>
#include <optional>
#include <string>
#include <memory>
#include <utility>
#include <vector>
#include "IGameElement.hpp"
#include "ResourceNode.hpp"
#include "core/type/TypeId.hpp"

namespace rts::core::model {

    // The built-in buildings by their old names. Only the seeds of the DataRegistry and the tests
    // use it: what a building is, is its typeId().
    enum class BuildingType {
        TownHall,
        Barracks
    };

    class Building : public IGameElement {
    public:
        // Where units go once they are trained.
        struct Rally {
            Vector2D point {};
            // Gatherers start on this kind of resource, as near to the point as there is room.
            std::optional<ResourceNode::ResourceType> gather {};
        };

        // Told of every trained unit, or step of research, and of the building it comes out of.
        using UnitSpawnFn = std::function<void(type::TypeId, const Building& building)>;
        static constexpr int kMaxTrainQueue = 5;

        // What BuildingMendSystem has to remember of it.
        struct Mend {
            int calmTicks { 0 };  // since it lost HP last, as long as it is hurt
            int beat { 0 };       // to the next HP it gets by itself
            int work { 0 };       // of its workers, in HP per tick of a second
            int paidHp { 0 };     // HP that are paid for but not yet given
            int restTicks { 0 };  // until its button can be used again

            bool operator==(const Mend&) const = default;
        };

        struct RuntimeState {
            std::vector<type::TypeId> trainQueue;
            float trainTimer { 0.0f };
            std::optional<Rally> rally {};
            bool completed { true };
            float buildTime { 0.0f };
            float buildProgress { 0.0f };
            bool autoRepair { false };
            bool hurried { false };
            Mend mend {};
        };

        // An id nobody registered gets the numbers of the barracks, since a constructor cannot
        // refuse. Check it with DataRegistry::building(TypeId) first.
        Building(type::TypeId typeId, Vector2D pos, int teamId);
        Building(BuildingType type, Vector2D pos, int teamId);

        // ===== IGameElement / IElement interface =====
        void tick(float dt) override;
        void update() override {}
        const GameState& state() const override { return m_state; }
        Vector2D getPosition() const override { return m_position; }
        void setPosition(const Vector2D& pos) override { m_position = pos; }

        void idle() override {}
        void stop() override {}
        void moveTo(const Vector2D&) override {}
        void patrol(const Vector2D&, const Vector2D&) override {}
        void holdPosition() override {}
        void attack(IGameElement*) override {}
        void attackMove(const Vector2D&) override {}
        void takeDamage(float amount, IGameElement* attacker) override;
        // Some blows do more to buildings (UnitStaticData::breach).
        float sufferBlow(const data::Blow& blow, int team) override;
        void gather(IGameElement*) override {}
        void build(int, const Vector2D&) override {}
        void cast(int, const Vector2D&) override {}
        void setSelected(bool selected) override { m_state.selected = selected; }
        int getTeamId() const override { return m_teamId; }
        void setTeamId(int teamId) override { m_teamId = teamId; }

        ActionType getAction() const override;

        // ===== Custom members =====
        // 이 건물의 타입 id. 해시·저장·전송에 쓸 수 있는 유일한 타입 표현이다.
        type::TypeId typeId() const noexcept { return m_typeId; }
        bool isDropOff() const noexcept;
        // 본진 건물인가. 완공 여부와 무관한 순수 데이터 질의다 — 짓는 중인 본진도
        // 본진이다 (패배 판정이 그렇게 동작한다).
        bool isMainBuilding() const noexcept;
        // 병력으로 집계되는 유닛을 하나라도 생산하는가. 별도 플래그가 아니라
        // produces 목록과 유닛의 countsAsArmy 에서 파생된다 — "바락인가"를 대신한다.
        bool producesArmy() const noexcept;
        // 자원을 캐는 유닛을 생산하는가. 자원을 집결지로 삼을 수 있는 건물이다.
        bool producesGatherers() const noexcept;
        core::data::ArmorType armorType() const override;
        std::string displayName() const override;
        float getHp() const { return m_hp; }
        float getMaxHp() const { return m_maxHp; }
        // Restores HP (clamped to [0, maxHp]); used by save/load.
        void setHp(float hp) { m_hp = hp < 0.f ? 0.f : (hp > m_maxHp ? m_maxHp : hp); }

        Mend& mend() noexcept { return m_mend; }
        const Mend& mend() const noexcept { return m_mend; }

        // ===== Construction =====
        // Puts the building into an under-construction state: workers advance the
        // progress toward buildTime, and most building features stay disabled until
        // it completes.
        void beginConstruction(float buildTimeSeconds, float startHp);
        // Advances construction by dt; returns true on the tick it completes.
        bool advanceConstruction(float dt);
        bool isComplete() const noexcept { return m_completed; }
        // There is something for a worker to do here: finish the building, or repair it.
        bool needsWork() const noexcept { return m_hp > 0.f && (!m_completed || m_hp < m_maxHp); }
        float buildProgress01() const noexcept;
        // One queue for all it works on: units, and steps of research (DataRegistry::researchStep).
        bool trainUnit(type::TypeId unit);
        // Takes the steps of research out of the queue, for when the building has fallen.
        std::vector<type::TypeId> takeResearch();
        bool isResearching() const;
        // Returns the cancelled unit or step so callers can refund its cost, or nullopt
        // when the queue was empty.
        std::optional<type::TypeId> cancelLastTrain();
        void setUnitSpawnFn(UnitSpawnFn fn);
        // Units of its team it is converting right now. They take up places like the one in the
        // queue does. ConversionSystem counts them anew in every tick.
        void setTrainees(const int count) noexcept { m_trainees = count; }
        int trainees() const noexcept { return m_trainees; }
        // Room for one more, next to the trainees and the unit in training.
        bool hasFreeSlot() const noexcept;
        int trainQueueSize() const { return static_cast<int>(m_trainQueue.size()); }
        // Invalid when there is no such entry.
        type::TypeId trainQueueAt(int i) const noexcept;
        float trainProgress() const noexcept;
        // Seconds until the unit in training comes out; 0 without one.
        float trainTimeLeft() const noexcept;

        // Whether it sends workers to damaged machines (BuildingStaticData::autoRepairRadius).
        void setAutoRepair(const bool value) noexcept { m_autoRepair = value; }
        bool isAutoRepairing() const noexcept { return m_autoRepair; }

        // Skips `share` of the training of the unit in work, once for each. False when there is
        // none, or when that would be more than what is left.
        bool hurryTraining(float share);
        // Whether the one in work was hurried; forgets it. For one that is called off.
        bool takeHurry() noexcept { return std::exchange(m_hurried, false); }

        void setRally(const Rally& rally) { m_rally = rally; }
        const std::optional<Rally>& rally() const noexcept { return m_rally; }
        RuntimeState runtimeState() const;
        void restoreRuntimeState(const RuntimeState& state);

    private:
        // Training time for the front-of-queue unit, from its static data; 0 without one. One that is
        // made of another kind leaves here as that kind, after the time that one takes.
        float currentTrainTime() const;

        type::TypeId m_typeId;
        Vector2D m_position;
        float m_maxHp;
        float m_hp;
        int m_teamId;
        float m_trainTimer = 0.f;
        int m_trainees = 0;
        std::deque<type::TypeId> m_trainQueue;
        UnitSpawnFn m_spawnFn;
        std::optional<Rally> m_rally {};
        bool m_completed = true;
        float m_buildTime = 0.f;
        float m_buildProgress = 0.f;
        bool m_autoRepair = false;
        bool m_hurried = false;
        Mend m_mend {};
        GameState m_state{};
    };

} // namespace rts::core::model

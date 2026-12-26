#pragma once
#include <vector>
#include <string>

#include "core/model/IGameElement.hpp"
#include "core/type/TypeId.hpp"

namespace rts::core::model {

    class ResourceNode : public IGameElement {
    public:
        enum class ResourceType : int { Gold = 0, Wood = 1 };

        ResourceNode(Vector2D pos,
                     ResourceType type,
                     int totalAmount,
                     int gatherAmount = 10,
                     float gatherDurationSeconds = 1.5f,
                     int maxGatherers = 3);

        // ── 채집 ─────────────────────────────────────────────────
        bool tryGather(int& amountOut) override;
        int  resourceType() const override { return static_cast<int>(m_type); }
        int  totalAmount()  const noexcept { return m_totalAmount; }
        int  remaining()    const noexcept { return m_remaining; }
        // Restores remaining amount (clamped to [0, total]); used by save/load.
        void setRemaining(int amount) noexcept {
            m_remaining = amount < 0 ? 0 : (amount > m_totalAmount ? m_totalAmount : amount);
        }
        bool isDepleted()   const noexcept { return m_remaining <= 0; }
        ResourceType type() const noexcept { return m_type; }
        // 이 자원의 타입 id. 정의는 .cpp 에 있다 — 헤더에서 DataRegistry 를
        // 인클루드하면 순환이 된다 (DataRegistry -> ResourceStaticData -> 여기).
        type::TypeId typeId() const noexcept;
        int gatherAmountPerTrip() const noexcept { return m_gatherAmount; }
        float gatherDurationSeconds() const noexcept { return m_gatherDurationSeconds; }
        int maxGatherers() const noexcept { return m_maxGatherers; }
        int reservedGathererCount() const noexcept;
        // A free slot, or one this worker already has.
        bool hasRoomFor(const IGameElement& worker) const;
        bool reserveGatherSlot(const IGameElement& worker);
        void releaseGatherSlot(const IGameElement& worker);
        bool hasGatherReservation(const IGameElement& worker) const;

        // ── IElement ─────────────────────────────────────────────
        void     update()                         override {}
        Vector2D getPosition()              const override { return m_position; }
        void     setPosition(const Vector2D& p)   override { m_position = p; }

        // ── IGameElement ─────────────────────────────────────────
        void tick(float)                          override {}
        const GameState& state()            const override { return m_state; }
        ActionType getAction()              const override {
            return m_remaining <= 0 ? ActionType::Dead : ActionType::Idle;
        }
        void setSelected(bool s)                  override { m_state.selected = s; }

        // no-ops
        void idle()                               override {}
        void stop()                               override {}
        void moveTo(const Vector2D&)              override {}
        void patrol(const Vector2D&, const Vector2D&) override {}
        void holdPosition()                       override {}
        void attack(IGameElement*)                override {}
        void attackMove(const Vector2D&)          override {}
        void takeDamage(float, IGameElement*)     override {}
        void gather(IGameElement*)                override {}
        void build(int, const Vector2D&)          override {}
        void cast(int, const Vector2D&)           override {}

        std::string displayName() const override;

    private:
        Vector2D     m_position;
        ResourceType m_type;
        int          m_totalAmount;
        int          m_remaining;
        int          m_gatherAmount;
        float        m_gatherDurationSeconds;
        int          m_maxGatherers;
        std::vector<const IGameElement*> m_reservedGatherers;
        GameState    m_state{};
    };
}

#pragma once
#include <vector>
#include <string>
#include <utility>

#include "core/model/IGameElement.hpp"
#include "core/type/TypeId.hpp"

namespace rts::core::model {

    class ResourceNode : public IGameElement {
    public:
        enum class ResourceType : int { Gold = 0, Mana = 1 };

        ResourceNode(Vector2D pos,
                     ResourceType type,
                     int totalAmount,
                     int gatherAmount = 10,
                     float gatherDurationSeconds = 1.5f,
                     int maxGatherers = 3,
                     int depletedGatherAmount = 0,
                     bool needsExtractor = false);

        // ── 채집 ─────────────────────────────────────────────────
        bool tryGather(int& amountOut) override;
        // Takes up to `takes` out of it, of which `gives` get to the player: of a smaller rest the same
        // part, rounded down. An empty one that still yields a little gives all of that.
        struct Drawn {
            int given { 0 };
            int lost { 0 };
        };
        Drawn draw(int takes, int gives);
        int  resourceType() const override { return static_cast<int>(m_type); }
        int  totalAmount()  const noexcept { return m_totalAmount; }
        int  remaining()    const noexcept { return m_remaining; }
        // Restores remaining amount (clamped to [0, total]); used by save/load.
        void setRemaining(int amount) noexcept {
            m_remaining = amount < 0 ? 0 : (amount > m_totalAmount ? m_totalAmount : amount);
        }
        // Nothing comes out of it any more. A node that still yields a little when it is empty
        // (depletedGatherAmount) never is.
        bool isDepleted()   const noexcept { return m_remaining <= 0 && m_depletedGatherAmount <= 0; }
        ResourceType type() const noexcept { return m_type; }
        // 이 자원의 타입 id. 정의는 .cpp 에 있다 — 헤더에서 DataRegistry 를
        // 인클루드하면 순환이 된다 (DataRegistry -> ResourceStaticData -> 여기).
        type::TypeId typeId() const noexcept;
        int gatherAmountPerTrip() const noexcept { return m_gatherAmount; }
        float gatherDurationSeconds() const noexcept { return m_gatherDurationSeconds; }
        int maxGatherers() const noexcept { return m_maxGatherers; }
        int depletedGatherAmount() const noexcept { return m_depletedGatherAmount; }

        // ── The building on top of it ────────────────────────────
        // Mana veins cannot be worked by hand: one team's building has to stand on them. Which
        // one does follows from the buildings in the world (EconomySystem::refreshExtractors),
        // so it is neither saved nor hashed.
        bool needsExtractor() const noexcept { return m_needsExtractor; }
        void clearExtractor() noexcept { m_builtOver = false; m_openTo = 0; }
        void setExtractor(const int teamId, const bool complete) noexcept {
            m_builtOver = true;
            m_openTo = complete ? teamId : 0;
        }
        // Something stands on it, finished or not. It is not seen or clicked then.
        bool isBuiltOver() const noexcept { return m_builtOver; }
        bool isOpenTo(const int teamId) const noexcept {
            return !m_needsExtractor || (m_openTo != 0 && m_openTo == teamId);
        }
        // How many of one side work here, for those who do so better together. Counted anew in every tick
        // (EconomySystem::countCrews), so it is neither saved nor hashed.
        void clearCrews() noexcept { m_crews.clear(); }
        void addToCrew(int teamId);
        int crewOf(int teamId) const noexcept;
        int reservedGathererCount() const noexcept;
        // A free slot, or one this worker already has, at a node its team can work.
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
            return isDepleted() ? ActionType::Dead : ActionType::Idle;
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
        int          m_depletedGatherAmount;
        bool         m_needsExtractor;
        bool         m_builtOver { false };
        int          m_openTo { 0 };  // team whose finished building stands on it, 0 = nobody's
        std::vector<const IGameElement*> m_reservedGatherers;
        std::vector<std::pair<int, int>> m_crews;  // team and number
        GameState    m_state{};
    };
}

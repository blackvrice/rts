#pragma once

namespace rts::core::model {
    namespace PlayerId {
        constexpr int Local = 1;
        constexpr int Enemy = 2;
    }

    // Production/build cost expressed in the three economy currencies.
    // food is a population reservation checked against capacity, not a stockpile.
    struct Cost {
        int gold { 0 };
        int mana { 0 };
        int food { 0 };
    };

    // No more than this however many houses stand. Four players at the cap are about
    // 380 units, which is what the simulation is measured for (docs/15 5장).
    constexpr int kMaxFoodCapacity = 160;

    struct PlayerResourceState {
        int gold { 1500 };
        int mana { 520 };
        int foodUsed { 24 };
        int foodCapacity { 32 };
        int army { 142 };
        int remains { 0 };       // kept at home (RemainsSystem)
        int remainsTicks { 0 };  // since its buildings last added one

        bool canAfford(const Cost& cost) const {
            return gold >= cost.gold &&
                   mana >= cost.mana &&
                   hasSupplyFor(cost);
        }

        // Losing a building can leave more units than the cap allows. What needs no
        // supply is still allowed then, such as the building that raises the cap again.
        bool hasSupplyFor(const Cost& cost) const {
            return cost.food == 0 || foodUsed + cost.food <= foodCapacity;
        }

        void pay(const Cost& cost) {
            gold -= cost.gold;
            mana -= cost.mana;
            foodUsed += cost.food;
        }

        void refund(const Cost& cost) {
            gold += cost.gold;
            mana += cost.mana;
            foodUsed -= cost.food;
            if (foodUsed < 0) foodUsed = 0;
        }
    };
}

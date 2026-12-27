#pragma once

#include "core/data/CombatTypes.hpp"
#include "core/model/IGameElement.hpp"
#include "core/model/Vector2D.hpp"

namespace rts::core::model {
    // How far above its position a flyer is drawn; the position itself is the ground below it.
    // Clicks and the drag box go by what the player sees, so this is a rule as well.
    inline constexpr float kFlyingAltitude = 56.0f;

    inline Vector2D liftedTo(const data::MovementDomain layer, const Vector2D& ground) {
        return { ground.x, ground.y - (layer == data::MovementDomain::Air ? kFlyingAltitude : 0.0f) };
    }

    // Where the picture of an element stands on the screen.
    inline Vector2D shownPosition(const IGameElement& element) {
        return liftedTo(element.movementDomain(), element.getPosition());
    }
}

#include "game/game/systems/GiveWay.hpp"

#include <algorithm>
#include <memory>

#include "core/model/Unit.hpp"
#include "core/path/GridLine.hpp"
#include "core/path/IGridQuery.hpp"
#include "core/sim/SimClock.hpp"
#include "core/world/GameWorld.hpp"
#include "game/game/systems/CollisionSystem.hpp"
#include "game/game/systems/WalkGeometry.hpp"

namespace rts::core::manager {
    namespace {
        using model::ActionType;
        using model::Unit;
        using sim::Fixed;
        using sim::FixedVec2;
        using walk::toFixed;
        using walk::toWorld;

        Fixed radiusOf(const Unit& unit) {
            return Fixed::fromFloat(unit.getCollisionRadius());
        }

        Fixed dot(const FixedVec2& a, const FixedVec2& b) {
            return a.x * b.x + a.y * b.y;
        }

        // The y axis points down, so this is the right hand of someone facing `heading`.
        FixedVec2 rightOf(const FixedVec2& heading) {
            return { -heading.y, heading.x };
        }

        // Unit vector, or zero for a unit that is not walking or has arrived.
        FixedVec2 headingOf(const world::GameWorld& world, const Unit& unit) {
            if (!unit.isTraveling()) {
                return {};
            }
            const FixedVec2 way = toFixed(unit.wayAhead(world.gridTransform())) - toFixed(unit.getPosition());
            const Fixed length = way.length();
            return length < Fixed::fromInt(1) ? FixedVec2 {} : FixedVec2 { way.x / length, way.y / length };
        }

        // Another unit as seen by a walking one.
        struct Sighting {
            Fixed ahead;  // along the heading, negative behind it
            Fixed right;  // beside the heading, negative on the left
        };

        Sighting sight(const FixedVec2& from, const FixedVec2& heading, const FixedVec2& to) {
            return { dot(to - from, heading), dot(to - from, rightOf(heading)) };
        }

        bool areFriends(const world::GameWorld& world, const Unit& a, const Unit& b) {
            return &a != &b && world.areAllies(a.getTeamId(), b.getTeamId());
        }

        // Friends on their way past each other in opposite directions. Not those about to
        // arrive: two after the same spot would make way for each other forever.
        bool areMeeting(const world::GameWorld& world, const Unit& a, const Unit& b) {
            if (!a.isTraveling() || !b.isTraveling() || !areFriends(world, a, b)) {
                return false;
            }
            const Fixed clearance = radiusOf(a) + radiusOf(b);
            const auto wayToGo = [](const Unit& unit) {
                return (toFixed(unit.finalTargetWorld()) - toFixed(unit.getPosition())).length();
            };
            return wayToGo(a) >= clearance && wayToGo(b) >= clearance &&
                   dot(headingOf(world, a), headingOf(world, b)) < Fixed {};
        }
    }

    bool letsPass(const world::GameWorld& world, const Unit& walker, const Unit& other) {
        if (walker.isFlying()) {
            // Nobody waits in the air. Only those that hover, and friends on the same way, keep apart.
            return walker.isTraveling() != other.isTraveling() ||
                   (walker.isTraveling() && (!areFriends(world, walker, other) || areMeeting(world, walker, other)));
        }
        if (!walker.isTraveling() || !areFriends(world, walker, other)) {
            return false;
        }
        return other.isAwayFromPost() || areMeeting(world, walker, other);
    }

    GiveWay::GiveWay(const world::GameWorld& world, const CollisionSystem& collision)
        : m_world(world)
        , m_collision(collision) {
        for (const auto& element : world.getElements()) {
            if (const auto* unit = dynamic_cast<const Unit*>(element.get()); unit && !unit->isFlying()) {
                m_units.push_back(unit);
            }
        }
    }

    bool GiveWay::isOpen(const Unit& unit, const FixedVec2& spot) const {
        const Fixed tile = Fixed::fromFloat(m_world.gridTransform().tileSize);
        return !path::anyTileOnLine(toFixed(unit.getPosition()), spot, tile, [this](const path::GridPos cell) {
                   return m_world.isTileBlocked(cell.x, cell.y);
               }) &&
               m_collision.canApplyUnitSeparationTo(m_world, unit, toWorld(spot));
    }

    std::optional<FixedVec2> GiveWay::roomBesideLane(const Unit& standing, bool& inTheWay) const {
        // Friends are noticed a little before they touch.
        constexpr Fixed kNotice = Fixed::fromInt(8);
        constexpr Fixed kAir = Fixed::fromInt(1);

        const FixedVec2 position = toFixed(standing.getPosition());
        std::optional<FixedVec2> room;
        Fixed nearest = Fixed::fromInt(30000);
        for (const Unit* walker : m_units) {
            if (!walker->isTraveling() || !areFriends(m_world, standing, *walker)) {
                continue;
            }
            const FixedVec2 from = toFixed(walker->getPosition());
            const Fixed clearance = radiusOf(*walker) + radiusOf(standing);
            const Fixed distance = (position - from).length();
            if (distance >= clearance + kNotice || distance >= nearest) {
                continue;
            }
            const FixedVec2 heading = headingOf(m_world, *walker);
            const Sighting seen = sight(from, heading, position);
            if (heading == FixedVec2 {} || seen.right.abs() >= clearance) {
                continue;
            }
            if (seen.ahead < Fixed {}) {
                inTheWay = inTheWay || distance < clearance;  // still passing
                continue;
            }
            const FixedVec2 right = rightOf(heading);
            const FixedVec2 toTheRight = position + right * (clearance + kAir - seen.right);
            const FixedVec2 toTheLeft = position - right * (clearance + kAir + seen.right);
            const bool rightFirst = seen.right >= Fixed {};
            const FixedVec2& first = rightFirst ? toTheRight : toTheLeft;
            const FixedVec2& second = rightFirst ? toTheLeft : toTheRight;
            if (isOpen(standing, first)) {
                room = first;
            } else if (isOpen(standing, second)) {
                room = second;
            } else {
                continue;  // no room for two here: the walker has to wait or find another way
            }
            nearest = distance;
            inTheWay = true;
        }
        return room;
    }

    bool GiveWay::stepAside(Unit& standing, const float dt) const {
        bool inTheWay = false;
        if (const auto room = roomBesideLane(standing, inTheWay)) {
            standing.leavePost();
            standing.stepTo(toWorld(*room), dt);
            return true;
        }
        const FixedVec2 position = toFixed(standing.getPosition());
        const auto touches = [&](const Unit& other, const FixedVec2& at) {
            return (toFixed(other.getPosition()) - at).length() < radiusOf(other) + radiusOf(standing);
        };
        const bool pushed = std::any_of(m_units.begin(), m_units.end(), [&](const Unit* other) {
            return other->isMakingRoom() && areFriends(m_world, standing, *other) && touches(*other, position);
        });
        if (pushed || (inTheWay && standing.isAwayFromPost())) {
            standing.leavePost();
            return false;
        }
        if (standing.isAwayFromPost() && !standing.isMakingRoom()) {
            // Someone merely close to it moves over, or this one gives up in a while.
            const bool taken = std::any_of(m_units.begin(), m_units.end(), [&](const Unit* other) {
                return other != &standing && other->getAction() != ActionType::Dead && !other->isTraveling() &&
                       !other->isAwayFromPost() &&
                       (toFixed(other->getPosition()) - standing.post()).length() < radiusOf(*other);
            });
            if (taken) {
                standing.settleHere();
                return false;
            }
        }
        standing.returnToPost(dt);
        return false;
    }

    void GiveWay::keepRight(Unit& walker) const {
        const FixedVec2 heading = headingOf(m_world, walker);
        if (heading == FixedVec2 {}) {
            return;
        }
        const FixedVec2 position = toFixed(walker.getPosition());
        constexpr Fixed kNotice = Fixed::fromInt(24);
        std::optional<Fixed> shift;  // to the right
        Fixed nearest = Fixed::fromInt(30000);
        for (const Unit* other : m_units) {
            const FixedVec2 at = toFixed(other->getPosition());
            const Fixed clearance = radiusOf(walker) + radiusOf(*other);
            const Fixed distance = (at - position).length();
            if (distance >= clearance + kNotice || distance >= nearest || !areMeeting(m_world, walker, *other)) {
                continue;
            }
            const Sighting seen = sight(position, heading, at);
            if (seen.ahead < Fixed {} || seen.right.abs() >= clearance) {
                continue;
            }
            nearest = distance;
            // Only past someone well to the right is it shorter to keep left.
            const bool keepLeft = seen.right > Fixed::fromInt(28);
            shift = keepLeft ? seen.right - clearance : clearance + seen.right;
        }
        if (!shift) {
            return;
        }
        const Fixed step = Fixed::fromFloat(walker.getMoveSpeed()) / Fixed::fromInt(sim::kLogicTickHz);
        const FixedVec2 spot = position + rightOf(heading) * std::clamp(*shift, -step, step);
        if (isOpen(walker, spot)) {
            walker.setPosition(toWorld(spot));
        }
        walker.skipWaypoints(m_world.gridTransform(), [this](const FixedVec2& from, const FixedVec2& to) {
            return !walk::anyTileOnPath(from, to, walk::kWalkedMargin,
                                        Fixed::fromFloat(m_world.gridTransform().tileSize),
                                        [this](const path::GridPos cell) {
                                            return m_world.gridQuery().isBlockedStatic(cell);
                                        });
        });
    }
}

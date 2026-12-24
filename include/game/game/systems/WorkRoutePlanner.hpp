#pragma once

#include <cstddef>
#include <optional>
#include <vector>

#include "core/model/Vector2D.hpp"
#include "core/model/WorkArea.hpp"
#include "core/path/GridTypes.hpp"
#include "core/sim/Fixed.hpp"

namespace rts::core::world {
    class GameWorld;
}

namespace rts::core::manager {
    struct WorkRoute {
        path::Path cells;                   // only where it turns, from the worker on
        std::optional<std::size_t> target;  // which area it leads to; none: as close as it gets
    };

    // The way of workers to a resource, a drop-off or a construction site. They walk
    // straight there, and take a route only when terrain or a structure is in between.
    //
    // PathManager cannot plan these walks. It keeps a unit's width away from every
    // structure, and that is exactly where workers do their job.
    //
    // Remembers where the structures are, so make a new one every tick.
    class WorkRoutePlanner {
    public:
        explicit WorkRoutePlanner(const world::GameWorld& world);

        // Nothing is in the way of a straight walk. Always true for a worker that is
        // itself inside blocked terrain: straight on is its way out.
        bool isClear(const model::Vector2D& from, const model::WorkArea& area) const;

        // A structure is in the way to the next cell of a route, built since it was made.
        bool isBlocked(const model::Vector2D& from, path::GridPos next) const;

        // The way on foot to the nearest of `areas`. Can search the whole map; `cellsLeft`
        // goes down by the number of cells looked at. nullopt: none can be reached, and
        // the worker is as close as it gets.
        std::optional<WorkRoute> plan(const model::Vector2D& from,
                                      const std::vector<model::WorkArea>& areas,
                                      int& cellsLeft) const;

        // False when water or walls cut the worker off. Cheap, because it leaves out
        // structures; use it to rule out targets before anybody starts walking.
        static bool canReach(const world::GameWorld& world, const model::Vector2D& from,
                             const model::WorkArea& area);

    private:
        struct Footprint {
            sim::FixedVec2 center;
            sim::FixedVec2 halfExtents;
        };

        // `own` is the center of the structure the walk leads to, which is not in its way.
        bool isStructureOnPath(const sim::FixedVec2& from, const sim::FixedVec2& to, sim::Fixed margin,
                               const sim::FixedVec2* own) const;

        const world::GameWorld& m_world;
        std::vector<Footprint> m_structures;
    };
}

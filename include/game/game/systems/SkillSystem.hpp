#pragma once

namespace rts::core::world {
    class GameWorld;
}

namespace rts::core::manager {
    // Skills that units use by themselves and that reach others around them: the light of the
    // fairies (LightData) and what bursts where a spirit strikes (BurstData).
    class SkillSystem {
    public:
        static void update(world::GameWorld& world);
    };
}

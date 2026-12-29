#pragma once

namespace rts::core::world {
    class GameWorld;
}

namespace rts::core::manager {
    // Machines get HP back from those who can repair (UnitStaticData::repair). The unit swings its
    // hammer like a weapon; what comes of it is decided here, because the player pays for each HP
    // and only a few can work on the same machine (RepairRule).
    //
    // Buildings whose player wants it (Building::isAutoRepairing) also send workers there, who go
    // back to their resource afterwards.
    class RepairSystem {
    public:
        // Right after the units have acted.
        static void update(world::GameWorld& world);
    };
}

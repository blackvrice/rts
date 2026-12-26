#pragma once

namespace rts::core::model {
    // How far a blow has come, for whoever draws it: `elapsed` of `length` seconds into the
    // wind-up or, once the hit has landed, into the recovery.
    struct AttackSwing {
        bool landed { false };
        float elapsed { 0.0f };
        float length { 0.0f };
    };
}

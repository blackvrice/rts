#pragma once

#include <string>

namespace rts::core::data {
    // Design-time description of a drawable sprite/animation clip. Loaded from
    // data/animations.json and consumed by the view models when they emit
    // DrawSprite commands, so visuals can be added/removed/changed without code.
    struct SpriteClip {
        std::string texture;        // path relative to the asset (Tiny Swords) root
        int frameCount { 1 };       // number of horizontal frames in the sheet
        float fps { 0.0f };         // playback speed; 0 = static (first frame)
        int sourceX { 0 };
        int sourceY { 0 };
        int sourceW { 0 };          // 0 = use the whole texture as one frame
        int sourceH { 0 };
        float displayW { 96.0f };   // world-space draw size
        float displayH { 96.0f };
        // Anchor offset subtracted from the entity position to get the draw
        // origin (drawX = pos.x - anchorX, drawY = pos.y - anchorY).
        float anchorX { 48.0f };
        float anchorY { 96.0f };
        bool trim { false };        // trim transparent border, bottom-centered
        // Frame in which a blow lands. The frames before it then fill the attack's wind-up and
        // the rest its recovery, whatever `fps` says. -1 = plays on the shared animation clock.
        int hitFrame { -1 };
        float launchHeight { 0.0f };  // clips of shots: height above the shooter's feet they leave at; 0 = the chest
        // How much larger than written there it is drawn (data/visual_scale.json). The sizes above have it already.
        float visualScale { 1.0f };
        float shadowW { 0.0f };     // width of the shadow the game draws; 0 = the sheet has its own

        float originalW() const noexcept { return displayW / visualScale; }
        float originalH() const noexcept { return displayH / visualScale; }

        // The size on the ground grows with the anchor, so the picture stays where it stands. It is always counted
        // from the original size: doing it twice is the same as doing it once.
        SpriteClip scaledTo(const float scale) const {
            SpriteClip result = *this;
            const float by = scale / visualScale;
            result.displayW *= by;
            result.displayH *= by;
            result.anchorX *= by;
            result.anchorY *= by;
            result.shadowW *= by;
            result.visualScale = scale;
            return result;
        }
    };
}

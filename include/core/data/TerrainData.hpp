#pragma once

#include <cstdint>
#include <string>

namespace rts::core::data {
    // A kind of land a map can be made of. Cells store the place in DataRegistry::themes(), and the
    // edge of a later one lies over an earlier one. The first is the meadow, which maps without
    // land of their own consist of.
    struct TerrainTheme {
        std::string id;
        std::string name;
        std::string ground;  // textures. The edges are empty for the first theme, over which all others lie
        std::string liquid;
        std::string shore;
        std::string edges;
        std::string cliff;  // the rock below its high ground, and its ramps
        std::uint32_t mapLand { 0x5E7F3CFFu };  // on the small maps, 0xRRGGBBAA
        std::uint32_t mapLiquid { 0x3C7F93FFu };
    };

    // Something that stands or lies on the land and belongs to nobody. Its place is the middle of
    // the lower edge of its picture.
    struct PropData {
        std::string id;
        std::string theme;
        std::string name;
        std::string texture;
        float w { 0.0f };
        float h { 0.0f };
        // Its foot in cells of 16, up from its place. Nothing walks or builds there. Zero for props
        // that units walk over.
        int blocksWide { 0 };
        int blocksDeep { 0 };

        bool isSolid() const noexcept { return blocksWide > 0 && blocksDeep > 0; }
    };
}

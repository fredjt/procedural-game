#pragma once
//
// material.h — material slots: the identity layer of the materials system.
//
// User rule: a material is a separate *item/entity*, not paint on top of
// another. Rock sitting in sand means rock is its own material with its own
// item identity, so gameplay (mining, placing, inventory) can query and act
// on it later. Placement truth is discrete per texel (see SplatMap::dominant);
// the visual blend band only smooths the boundary between two materials.
//

#include <cstdint>

namespace demo {

enum MaterialSlot : uint8_t {
    MAT_DIRT  = 0,
    MAT_ROCK  = 1,
    MAT_SAND  = 2,   // reserved for the biome pass
    MAT_GRASS = 3,   // reserved for the biome pass
    MAT_COUNT = 4,
};

inline const char* materialName(int slot) {
    switch (slot) {
        case MAT_DIRT:  return "dirt";
        case MAT_ROCK:  return "rock";
        case MAT_SAND:  return "sand";
        case MAT_GRASS: return "grass";
        default:        return "?";
    }
}

} // namespace demo

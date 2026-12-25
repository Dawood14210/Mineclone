#pragma once

// A handcrafted demo chunk for M1 so the textured mesh has something
// interesting to draw: stepped grass terrain with a dirt/stone cutaway at
// the borders, a sand-and-water pond, a plank dock, one small tree, and a
// tiny plank/log/glass hut. Together they exercise every v1 block type.
//
// This is deliberately NOT world generation: seeded heightmap terrain with
// FastNoiseLite arrives in M2, and this function will go away then.

#include "chunk.hpp"

namespace cubestead::game {

[[nodiscard]] Chunk make_demo_chunk();

}  // namespace cubestead::game

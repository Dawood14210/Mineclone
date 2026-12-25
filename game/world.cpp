#include "world.hpp"

#include <utility>

namespace cubestead::game {
namespace {

[[nodiscard]] int abs_int(int value) noexcept {
    return value < 0 ? -value : value;
}

[[nodiscard]] bool within_radius(ChunkCoord coord, ChunkCoord center,
                                 int radius) noexcept {
    return abs_int(coord.x - center.x) <= radius &&
           abs_int(coord.z - center.z) <= radius;
}

}  // namespace

World::World(WorldGenerator generator) : generator_(std::move(generator)) {}

bool World::has_chunk(ChunkCoord coord) const {
    return chunks_.find(coord) != chunks_.end();
}

const Chunk* World::find_chunk(ChunkCoord coord) const {
    const auto it = chunks_.find(coord);
    return it == chunks_.end() ? nullptr : &it->second;
}

Chunk* World::find_chunk(ChunkCoord coord) {
    const auto it = chunks_.find(coord);
    return it == chunks_.end() ? nullptr : &it->second;
}

Chunk& World::ensure_chunk(ChunkCoord coord) {
    const auto it = chunks_.find(coord);
    if (it != chunks_.end()) {
        return it->second;
    }
    const auto inserted = chunks_.emplace(coord, generator_.generate(coord));
    return inserted.first->second;
}

const Chunk& World::insert_chunk(Chunk chunk) {
    const ChunkCoord coord = chunk.coord();
    const auto it = chunks_.insert_or_assign(coord, std::move(chunk)).first;
    return it->second;
}

bool World::unload_chunk(ChunkCoord coord) {
    return chunks_.erase(coord) > 0u;
}

std::size_t World::unload_far(ChunkCoord center, int radius) {
    std::size_t removed = 0;
    for (auto it = chunks_.begin(); it != chunks_.end();) {
        if (!within_radius(it->first, center, radius)) {
            it = chunks_.erase(it);
            ++removed;
        } else {
            ++it;
        }
    }
    return removed;
}

std::vector<ChunkCoord> World::chunk_coords() const {
    std::vector<ChunkCoord> coords;
    coords.reserve(chunks_.size());
    for (const auto& entry : chunks_) {
        coords.push_back(entry.first);
    }
    return coords;
}

BlockType World::block_at_world(int world_x, int world_y, int world_z) const {
    if (world_y < 0 || world_y >= kChunkHeight) {
        return BlockType::Air;
    }
    const Chunk* chunk = find_chunk(ChunkCoord{world_to_chunk_coord(world_x),
                                               world_to_chunk_coord(world_z)});
    return chunk == nullptr ? BlockType::Air
                            : chunk->block_at_world(world_x, world_y, world_z);
}

bool World::set_block_world(int world_x, int world_y, int world_z,
                            BlockType block) {
    Chunk* chunk = find_chunk(ChunkCoord{world_to_chunk_coord(world_x),
                                         world_to_chunk_coord(world_z)});
    if (chunk == nullptr) {
        return false;
    }
    return chunk->set(chunk_local_coord(world_x), world_y,
                      chunk_local_coord(world_z), block);
}

}  // namespace cubestead::game

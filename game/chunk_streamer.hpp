#pragma once

// Coordinates chunk generation + meshing around the player (PRD M2).
//
// Main-thread API, worker-thread jobs:
//   * update(focus) finds the (2*radius+1)^2 chunks wanted around `focus`.
//     For each one that is neither meshed nor already in flight it submits
//     a job: generate the 3x3 neighbourhood from the seed, snapshot it,
//     mesh the centre chunk. Jobs touch only their own copies of generated
//     chunks — never the World's mutable state.
//   * Ready futures are harvested in the same call: the generated centre
//     chunk is stored in the World and the plain mesh data is returned to
//     the caller, who uploads it on the main thread.
//   * Chunks that fall outside the radius are unloaded from the World and
//     reported so the caller can free their GPU meshes. Late results for
//     chunks the player has already left behind are discarded. Together
//     these bound memory to O(radius^2) chunks regardless of how far or
//     how long the player walks.
//
// There is no editing yet (M4), so a chunk keeps the exact blocks its seed
// generates; regenerating an unloaded chunk after the player returns is
// therefore lossless for now.

#include <cstddef>
#include <future>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "chunk.hpp"
#include "chunk_mesher.hpp"
#include "job_system.hpp"
#include "world.hpp"
#include "worldgen.hpp"

namespace cubestead::game {

struct HarvestedChunk {
    ChunkCoord coord{};
    ChunkMeshData mesh;  // plain CPU data; upload on the main thread
};

struct StreamerUpdate {
    std::vector<HarvestedChunk> ready;   // newly meshed chunks to upload
    std::vector<ChunkCoord> unloaded;    // coords whose GPU meshes to free
};

class ChunkStreamer {
public:
    ChunkStreamer(WorldGenParams params, int render_radius_chunks = 4,
                  std::size_t worker_threads = 0);

    ChunkStreamer(const ChunkStreamer&) = delete;
    ChunkStreamer& operator=(const ChunkStreamer&) = delete;
    ChunkStreamer(ChunkStreamer&&) = delete;
    ChunkStreamer& operator=(ChunkStreamer&&) = delete;

    // Main-thread per-frame call. Submits missing work, unloads far
    // chunks, and harvests finished meshes.
    StreamerUpdate update(ChunkCoord focus);

    [[nodiscard]] const World& world() const noexcept { return world_; }
    // Mutable access for the owning (main) thread, e.g. priming the spawn
    // area or, from M4, applying player edits. Never call from a worker.
    [[nodiscard]] World& world() noexcept { return world_; }
    [[nodiscard]] int render_radius() const noexcept { return render_radius_; }
    [[nodiscard]] std::size_t meshed_count() const noexcept {
        return meshed_.size();
    }
    [[nodiscard]] std::size_t inflight_count() const noexcept {
        return inflight_.size();
    }
    [[nodiscard]] std::size_t chunk_count() const noexcept {
        return world_.chunk_count();
    }

    // Chebyshev distance <= radius (a square of chunks around `center`).
    [[nodiscard]] static bool in_radius(ChunkCoord coord, ChunkCoord center,
                                        int radius) noexcept;

    // All chunk coords in the square, nearest first (ties broken by z, x
    // so submission order is deterministic).
    [[nodiscard]] static std::vector<ChunkCoord> chunks_in_radius(ChunkCoord center,
                                                                  int radius);

private:
    struct MeshJobResult {
        ChunkCoord coord{};
        Chunk chunk;
        ChunkMeshData mesh;
    };

    WorldGenParams params_{};
    int render_radius_ = 4;
    World world_;
    engine::JobSystem jobs_;  // declared before inflight_: futures die first
    std::unordered_map<ChunkCoord, std::future<MeshJobResult>, ChunkCoordHash>
        inflight_;
    std::unordered_set<ChunkCoord, ChunkCoordHash> meshed_;
};

}  // namespace cubestead::game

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
// Edited chunks (M4+): player edits mutate the World on the main thread;
// record_edit() then snapshots the chunk into edited_chunks_, the
// persistence overlay. When a chunk (re)generates, an overlay copy (if
// any) replaces the generated blocks and the chunk remeshes from the
// World, so edits survive unloading and, via save_game (M5), restarts.
// Without an overlay a chunk always keeps the exact blocks its seed
// generates, so regeneration is lossless.

#include <cstddef>
#include <future>
#include <optional>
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

    // Marks a chunk's mesh as stale because its blocks changed (an edit).
    // Bumps the chunk's version so any in-flight (now stale) job result is
    // discarded on harvest, and queues a remesh from a fresh snapshot of
    // the World. The previous GPU mesh stays up until the remesh result
    // replaces it.
    void invalidate_chunk(ChunkCoord coord);

    // Records the current World blocks of `coord` as an edited chunk
    // (persistence overlay). Call after a successful edit in that chunk.
    // No-op when the chunk is not loaded.
    void record_edit(ChunkCoord coord);

    // Replaces the persistence overlay (used when loading a save). Takes
    // ownership of the map.
    void set_edited_chunks(
        std::unordered_map<ChunkCoord, Chunk, ChunkCoordHash> edited);

    [[nodiscard]] const std::unordered_map<ChunkCoord, Chunk, ChunkCoordHash>&
    edited_chunks() const noexcept {
        return edited_chunks_;
    }
    [[nodiscard]] std::size_t edited_chunk_count() const noexcept {
        return edited_chunks_.size();
    }

    // Loads `coord` into the World synchronously if needed, applying the
    // edited-chunk overlay when one exists. Used to prime the spawn area
    // before the first streamer update so physics has ground to stand on.
    void ensure_chunk_loaded(ChunkCoord coord);

    // Sets the render radius in chunks, clamped to [1, 8]. Takes effect
    // on the next update(): newly wanted chunks generate, far ones unload.
    void set_render_radius(int radius_chunks);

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
        // Present for generation jobs (centre chunk to store on harvest);
        // empty for remesh jobs, whose block data already lives in World.
        std::optional<Chunk> generated_chunk;
        ChunkMeshData mesh;
        unsigned int version = 0;  // chunk version at submission time
    };

    [[nodiscard]] unsigned int version_of(ChunkCoord coord) const;

    WorldGenParams params_{};
    int render_radius_ = 4;
    World world_;
    engine::JobSystem jobs_;  // declared before inflight_: futures die first
    std::unordered_map<ChunkCoord, std::future<MeshJobResult>, ChunkCoordHash>
        inflight_;
    std::unordered_set<ChunkCoord, ChunkCoordHash> meshed_;
    // Per-chunk edit counters: a job result only applies when its version
    // still matches, which is how edits racing in-flight jobs stay safe.
    std::unordered_map<ChunkCoord, unsigned int, ChunkCoordHash> chunk_versions_;
    std::unordered_set<ChunkCoord, ChunkCoordHash> remesh_pending_;
    // Persistence overlay: full block data for every edited chunk. Kept
    // across unloads so edits (and saves) survive streaming.
    std::unordered_map<ChunkCoord, Chunk, ChunkCoordHash> edited_chunks_;
};

}  // namespace cubestead::game

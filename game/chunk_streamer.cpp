#include "chunk_streamer.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <utility>

#include "chunk_snapshot.hpp"

namespace cubestead::game {
namespace {

[[nodiscard]] int abs_int(int value) noexcept {
    return value < 0 ? -value : value;
}

[[nodiscard]] int clamp_radius(int radius) noexcept {
    return radius < 0 ? 0 : radius;
}

}  // namespace

ChunkStreamer::ChunkStreamer(WorldGenParams params, int render_radius_chunks,
                             std::size_t worker_threads)
    : params_(params),
      render_radius_(clamp_radius(render_radius_chunks)),
      world_(WorldGenerator(params)),
      jobs_(worker_threads) {}

bool ChunkStreamer::in_radius(ChunkCoord coord, ChunkCoord center,
                              int radius) noexcept {
    return abs_int(coord.x - center.x) <= radius &&
           abs_int(coord.z - center.z) <= radius;
}

std::vector<ChunkCoord> ChunkStreamer::chunks_in_radius(ChunkCoord center,
                                                        int radius) {
    const int r = clamp_radius(radius);
    std::vector<ChunkCoord> coords;
    coords.reserve(static_cast<std::size_t>((2 * r + 1) * (2 * r + 1)));
    for (int dz = -r; dz <= r; ++dz) {
        for (int dx = -r; dx <= r; ++dx) {
            coords.push_back(ChunkCoord{center.x + dx, center.z + dz});
        }
    }
    std::sort(coords.begin(), coords.end(),
              [&center](const ChunkCoord& a, const ChunkCoord& b) {
                  const int ax = a.x - center.x;
                  const int az = a.z - center.z;
                  const int bx = b.x - center.x;
                  const int bz = b.z - center.z;
                  const int dist_a = ax * ax + az * az;
                  const int dist_b = bx * bx + bz * bz;
                  if (dist_a != dist_b) {
                      return dist_a < dist_b;
                  }
                  if (a.z != b.z) {
                      return a.z < b.z;
                  }
                  return a.x < b.x;
              });
    return coords;
}

StreamerUpdate ChunkStreamer::update(ChunkCoord focus) {
    StreamerUpdate result;

    // 1. Unload everything outside the wanted square: block data and the
    //    meshed marker, reporting coords so the caller frees GPU meshes.
    //    In-flight jobs for those coords finish into the void in step 3.
    for (const ChunkCoord coord : world_.chunk_coords()) {
        if (!in_radius(coord, focus, render_radius_)) {
            world_.unload_chunk(coord);
            remesh_pending_.erase(coord);
            if (meshed_.erase(coord) > 0u) {
                result.unloaded.push_back(coord);
            }
        }
    }

    // 2. Submit jobs for wanted chunks that are missing or stale.
    //    Missing block data -> generation job (3x3 from seed, on the worker).
    //    Present but edited   -> remesh job from a snapshot of the current
    //    World taken here on the main thread. Both carry the chunk's
    //    current version so stale results can be discarded at harvest.
    const std::vector<ChunkCoord> wanted = chunks_in_radius(focus, render_radius_);
    for (const ChunkCoord coord : wanted) {
        const bool needs_remesh = remesh_pending_.contains(coord);
        if (inflight_.contains(coord)) {
            continue;
        }
        if (meshed_.contains(coord) && !needs_remesh) {
            continue;
        }
        const unsigned int version = version_of(coord);
        std::future<MeshJobResult> future;
        if (world_.has_chunk(coord)) {
            ChunkSnapshot snapshot = make_snapshot_from_world(world_, coord);
            future = jobs_.submit(
                [snapshot = std::move(snapshot), coord, version]() mutable {
                    ChunkMeshData mesh = build_chunk_mesh(snapshot);
                    return MeshJobResult{coord, std::nullopt, std::move(mesh),
                                         version};
                });
        } else {
            const WorldGenParams params = params_;
            future = jobs_.submit([params, coord, version]() {
                // Runs entirely on a worker with private copies: generate
                // the 3x3 neighbourhood from the seed, snapshot, mesh.
                WorldGenerator generator(params);
                std::array<Chunk, 9> neighbourhood;
                neighbourhood.fill(Chunk{});
                int index = 0;
                for (int dz = -1; dz <= 1; ++dz) {
                    for (int dx = -1; dx <= 1; ++dx) {
                        neighbourhood[static_cast<std::size_t>(index)] =
                            generator.generate(
                                ChunkCoord{coord.x + dx, coord.z + dz});
                        ++index;
                    }
                }
                const ChunkSnapshot snapshot =
                    make_snapshot_from_chunks(coord, neighbourhood);
                ChunkMeshData mesh = build_chunk_mesh(snapshot);
                Chunk centre = std::move(neighbourhood[4]);
                return MeshJobResult{coord, std::move(centre), std::move(mesh),
                                     version};
            });
        }
        inflight_.emplace(coord, std::move(future));
    }

    // 3. Harvest finished jobs without blocking.
    for (auto it = inflight_.begin(); it != inflight_.end();) {
        if (it->second.wait_for(std::chrono::seconds(0)) != std::future_status::ready) {
            ++it;
            continue;
        }
        MeshJobResult job_result;
        bool ok = true;
        try {
            job_result = it->second.get();
        } catch (...) {
            ok = false;  // discarded; retried next update like any missing chunk
        }
        const ChunkCoord coord = it->first;
        it = inflight_.erase(it);
        if (!ok || job_result.version != version_of(coord) ||
            !in_radius(coord, focus, render_radius_)) {
            continue;  // stale (edited or player left) or failed: drop silently
        }
        const auto edited_it = edited_chunks_.find(coord);
        if (job_result.generated_chunk && edited_it != edited_chunks_.end() &&
            !world_.has_chunk(coord)) {
            // An edited overlay (live edit or loaded save) replaces the
            // freshly generated blocks. The mesh from this job was built
            // from purely generated data, so discard it: insert the
            // edited copy and queue a World-snapshot remesh instead.
            // Loaded, meshed neighbours remesh too — their border halo
            // against this chunk just changed.
            world_.insert_chunk(edited_it->second);
            ++chunk_versions_[coord];
            remesh_pending_.insert(coord);
            const ChunkCoord neighbours[4] = {
                ChunkCoord{coord.x + 1, coord.z}, ChunkCoord{coord.x - 1, coord.z},
                ChunkCoord{coord.x, coord.z + 1}, ChunkCoord{coord.x, coord.z - 1}};
            for (const ChunkCoord neighbour : neighbours) {
                if (meshed_.contains(neighbour)) {
                    invalidate_chunk(neighbour);
                }
            }
            continue;
        }
        if (job_result.generated_chunk && !world_.has_chunk(coord)) {
            world_.insert_chunk(std::move(*job_result.generated_chunk));
        }
        remesh_pending_.erase(coord);
        meshed_.insert(coord);
        result.ready.push_back(
            HarvestedChunk{coord, std::move(job_result.mesh)});
    }

    return result;
}

void ChunkStreamer::invalidate_chunk(ChunkCoord coord) {
    ++chunk_versions_[coord];
    remesh_pending_.insert(coord);
    meshed_.erase(coord);
}

void ChunkStreamer::record_edit(ChunkCoord coord) {
    if (const Chunk* chunk = world_.find_chunk(coord)) {
        edited_chunks_[coord] = *chunk;
    }
}

void ChunkStreamer::set_edited_chunks(
    std::unordered_map<ChunkCoord, Chunk, ChunkCoordHash> edited) {
    edited_chunks_ = std::move(edited);
}

void ChunkStreamer::ensure_chunk_loaded(ChunkCoord coord) {
    if (world_.has_chunk(coord)) {
        return;
    }
    if (const auto it = edited_chunks_.find(coord);
        it != edited_chunks_.end()) {
        world_.insert_chunk(it->second);
    } else {
        world_.ensure_chunk(coord);
    }
}

void ChunkStreamer::set_render_radius(int radius_chunks) {
    render_radius_ = radius_chunks < 1 ? 1 : (radius_chunks > 8 ? 8 : radius_chunks);
}

unsigned int ChunkStreamer::version_of(ChunkCoord coord) const {
    const auto it = chunk_versions_.find(coord);
    return it == chunk_versions_.end() ? 0u : it->second;
}

}  // namespace cubestead::game

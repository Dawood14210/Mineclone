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
            if (meshed_.erase(coord) > 0u) {
                result.unloaded.push_back(coord);
            }
        }
    }

    // 2. Submit generation+meshing jobs for wanted chunks we do not have.
    const std::vector<ChunkCoord> wanted = chunks_in_radius(focus, render_radius_);
    for (const ChunkCoord coord : wanted) {
        if (meshed_.contains(coord) || inflight_.contains(coord)) {
            continue;
        }
        const WorldGenParams params = params_;
        std::future<MeshJobResult> future = jobs_.submit([params, coord]() {
            // Runs entirely on a worker with private copies: generate the
            // 3x3 neighbourhood from the seed, snapshot, mesh the centre.
            WorldGenerator generator(params);
            std::array<Chunk, 9> neighbourhood;
            neighbourhood.fill(Chunk{});
            int index = 0;
            for (int dz = -1; dz <= 1; ++dz) {
                for (int dx = -1; dx <= 1; ++dx) {
                    neighbourhood[static_cast<std::size_t>(index)] =
                        generator.generate(ChunkCoord{coord.x + dx, coord.z + dz});
                    ++index;
                }
            }
            const ChunkSnapshot snapshot =
                make_snapshot_from_chunks(coord, neighbourhood);
            ChunkMeshData mesh = build_chunk_mesh(snapshot);
            Chunk centre = std::move(neighbourhood[4]);
            return MeshJobResult{coord, std::move(centre), std::move(mesh)};
        });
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
        if (!ok || !in_radius(coord, focus, render_radius_)) {
            continue;  // stale (player left) or failed: drop silently
        }
        world_.insert_chunk(std::move(job_result.chunk));
        meshed_.insert(coord);
        result.ready.push_back(
            HarvestedChunk{coord, std::move(job_result.mesh)});
    }

    return result;
}

}  // namespace cubestead::game

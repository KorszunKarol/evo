/**
 * @file genome_storage.h
 * @brief In-memory storage and creation utilities for serialized genomes.
 */

#pragma once

#include <filesystem>
#include <span>
#include <unordered_map>
#include <vector>

#include <flatbuffers/flatbuffers.h>

#include "evolution/genetics/genome_types.h"
#include "evolution/genetics/rng.h"
#include "genome_generated.h"

namespace evolution::genetics {

/**
 * @brief Hash serialized genome buffers using 64-bit FNV-1a.
 * @param buffer Byte span representing a serialized genome (id field zeroed).
 * @return Deterministic 64-bit hash value.
 * @throws None.
 * @complexity O(N) where N = buffer.size().
 * @note Used internally by GenomeStorage to derive GenomeId values.
 * @warning Buffer must correspond to a valid genome schema; no validation performed.
 * @threadsafe @notthreadsafe Caller must serialize/halt concurrently for deterministic behaviour.
 */
[[nodiscard]] GenomeId HashGenomeBuffer(std::span<const std::uint8_t> buffer) noexcept;

/**
 * @brief Manage genome serialization buffers and deterministic creation routines.
 * @param None.
 * @return None.
 * @throws None.
 * @complexity Construction is O(1); storage operations vary as documented per method.
 * @note Currently stores genomes solely in-memory; persistence hooks arrive in later milestones.
 * @warning Not thread-safe; synchronize externally if accessed from multiple threads.
 * @threadsafe @notthreadsafe.
 */
/// Founder-only prior options; they change initial wiring, never mutation or inheritance.
struct FounderPriorOptions {
    /// Cancel the pursuit detector's no-prey brake on forward output and add a hunger drive
    /// to it (EVOL_FOUNDER_SEARCH; analysis/scent_v1/astra_1_reply.md (b)).
    bool search{false};
    /// Founders get the scent input layout (176 inputs, 18 outputs: EVOL_SCENT_INPUTS) ...
    bool scent_inputs{false};
    /// ... with weak, correctly mapped scent steering weights (EVOL_SCENT_FOUNDERS=seeded).
    bool scent_seeded{false};
    /// Founders use the compact 41/8 bilateral developmental AffinityBrain instead of legacy modules.
    bool affinity_brain{false};
};

class GenomeStorage {
public:
    /**
     * @brief Default constructor for empty storage.
     * @param None.
     * @return None.
     * @throws None.
     * @complexity O(1).
     * @note Initializes deterministic RNG with zero seed; reseed via create_random inputs.
     * @warning Storage remains empty until insert/create_random invoked.
     * @threadsafe @notthreadsafe.
     */
    GenomeStorage() = default;

    /**
     * @brief Create and insert a random seed genome using the provided seed.
     * @param seed Deterministic seed applied to genome synthesis.
     * @return Stable GenomeId assigned to the inserted genome.
     * @throws None.
     * @complexity O(M) where M equals serialized genome size.
     * @note Generates both body and brain content with bounded parameter ranges.
     * @warning Seed collisions still yield distinct genomes due to hashing; do not assume id == seed.
     * @threadsafe @notthreadsafe.
     */
    [[nodiscard]] GenomeId create_random(std::uint64_t seed, FounderPriorOptions options = {});

    /**
     * @brief Insert an already-constructed genome object and materialize storage buffers.
     * @param genome_obj Object-based genome representation (id optional; recomputed when zero).
     * @return Stable GenomeId stored within the serialized buffer.
     * @throws None.
     * @complexity O(M) serialization plus O(log N) average hash map insertion.
     * @note Reuses existing genomes when an identical hash is already present.
     * @warning Passing conflicting ids triggers replacement of the stored id with recomputed hash.
     * @threadsafe @notthreadsafe.
     */
    [[nodiscard]] GenomeId insert(evolution::genome::GenomeT genome_obj);

    /**
     * @brief Access a stored genome by identifier.
     * @param id Genome identifier previously returned by create_random or insert.
     * @return Pointer to immutable Genome table; nullptr when id missing.
     * @throws None.
     * @complexity O(1) average hash lookup.
     * @note Returned pointer remains valid until the storage mutates (insert/erase).
     * @warning Do not retain pointer beyond storage lifetime.
     * @threadsafe @notthreadsafe.
     */
    [[nodiscard]] const evolution::genome::Genome* get(GenomeId id) const noexcept;

    /**
     * @brief Access the stored serialized FlatBuffer for a genome.
     * @param id Genome identifier previously returned by create_random/insert/import.
     * @return Byte span over the immutable buffer; empty when id missing.
     * @throws None.
     * @complexity O(1) average hash lookup.
     * @note Returned span remains valid until the storage mutates.
     * @warning Do not retain beyond storage lifetime or across insert/import calls.
     * @threadsafe @notthreadsafe.
     */
    [[nodiscard]] std::span<const std::uint8_t> serialized(GenomeId id) const noexcept;

    /**
     * @brief Check whether the storage contains a genome identifier.
     * @param id Genome identifier to query.
     * @return true when present, false otherwise.
     * @throws None.
     * @complexity O(1) average.
     * @note Utility for deterministic reproduction pipelines.
     * @warning Unchecked ids may correspond to stale handles after manual erasure (future feature).
     * @threadsafe @notthreadsafe.
     */
    [[nodiscard]] bool contains(GenomeId id) const noexcept;

    /**
     * @brief Retrieve ordered view of all genome identifiers.
     * @param None.
     * @return Vector copy of insertion-ordered identifiers.
     * @throws None.
     * @complexity O(N) to copy where N equals genome count.
     * @note Preserves deterministic ordering for telemetry dumps.
     * @warning Copying can be expensive for large populations; prefer iterating via callback (future API).
     * @threadsafe @notthreadsafe.
     */
    [[nodiscard]] std::vector<GenomeId> ids() const;

    /**
     * @brief Persist selected genomes into a deterministic binary cohort file.
     * @param path Destination file path.
     * @param ids Ordered genome identifiers to write.
     * @return Number of genomes written.
     * @throws std::runtime_error on missing genomes or I/O failure.
     * @complexity O(total serialized bytes).
     * @note File format is intentionally simple and versioned for cold-transfer harnesses.
     * @warning Telemetry must not read this path during simulation; it is an external artifact.
     * @threadsafe @notthreadsafe.
     */
    std::size_t export_genomes(const std::filesystem::path& path,
                               std::span<const GenomeId> ids) const;

    /**
     * @brief Import genomes from a binary cohort file.
     * @param path Source cohort file.
     * @param max_count Optional cap; 0 imports every genome in the file.
     * @return Ordered genome ids inserted into storage.
     * @throws std::runtime_error on invalid cohort data or I/O failure.
     * @complexity O(total serialized bytes).
     * @note Imported genomes are unpacked and reinserted so ids/cached traits are canonical.
     * @warning Mutates storage; existing pointers/spans may be invalidated.
     * @threadsafe @notthreadsafe.
     */
    std::vector<GenomeId> import_genomes(const std::filesystem::path& path,
                                         std::size_t max_count = 0);

private:
    using Buffer = flatbuffers::DetachedBuffer;

    [[nodiscard]] GenomeId insert_buffer(Buffer buffer);

    std::unordered_map<GenomeId, Buffer> genomes_{};
    std::vector<GenomeId> insertion_order_{};
};

}  // namespace evolution::genetics

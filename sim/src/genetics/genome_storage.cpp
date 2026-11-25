#include "evolution/genetics/genome_storage.h"
#include "founder_genomes.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <fstream>
#include <limits>
#include <memory>
#include <span>
#include <stdexcept>
#include <utility>
#include <vector>

#include <spdlog/spdlog.h>

#include "evolution/genetics/derived_traits.h"
#include "evolution/genetics/genome_ops.h"

namespace evolution::genetics {

namespace {

constexpr std::array<char, 8> kCohortMagic{'E', 'V', 'O', 'G', 'C', 'O', 'H', '1'};
constexpr std::uint32_t kCohortVersion = 1;

flatbuffers::DetachedBuffer PackGenome(const evolution::genome::GenomeT& genome) {
    flatbuffers::FlatBufferBuilder builder(2048);
    const auto offset = evolution::genome::Genome::Pack(builder, &genome);
    builder.Finish(offset);
    return builder.Release();
}

void WriteU32(std::ostream& out, std::uint32_t value) {
    out.write(reinterpret_cast<const char*>(&value), sizeof(value));
}

void WriteU64(std::ostream& out, std::uint64_t value) {
    out.write(reinterpret_cast<const char*>(&value), sizeof(value));
}

[[nodiscard]] std::uint32_t ReadU32(std::istream& in) {
    std::uint32_t value = 0;
    in.read(reinterpret_cast<char*>(&value), sizeof(value));
    if (!in) {
        throw std::runtime_error("truncated genome cohort header");
    }
    return value;
}

[[nodiscard]] std::uint64_t ReadU64(std::istream& in) {
    std::uint64_t value = 0;
    in.read(reinterpret_cast<char*>(&value), sizeof(value));
    if (!in) {
        throw std::runtime_error("truncated genome cohort entry");
    }
    return value;
}

evolution::genome::TraitsCacheT MakeTraitsCache(const DerivedTraits& traits) {
    evolution::genome::TraitsCacheT cache{};
    cache.mass = static_cast<float>(traits.mass);
    cache.basal_rate = static_cast<float>(traits.basal_rate);
    cache.brain_cost = static_cast<float>(traits.brain_cost);
    cache.brain_params = static_cast<float>(traits.brain_params);
    cache.module_count =
        static_cast<std::uint16_t>(std::min<std::size_t>(std::numeric_limits<std::uint16_t>::max(),
                                                         traits.module_count));
    cache.trait_latent.clear();
    cache.trait_latent.reserve(traits.trait_latent.size());
    for (double value : traits.trait_latent) {
        cache.trait_latent.push_back(static_cast<float>(value));
    }
    return cache;
}

}  // namespace

GenomeId HashGenomeBuffer(std::span<const std::uint8_t> buffer) noexcept {
    constexpr GenomeId kOffset = 1469598103934665603ULL;
    constexpr GenomeId kPrime = 1099511628211ULL;
    GenomeId hash = kOffset;
    for (const auto byte : buffer) {
        hash ^= static_cast<GenomeId>(byte);
        hash *= kPrime;
    }
    return hash;
}

GenomeId GenomeStorage::create_random(std::uint64_t seed, FounderPriorOptions options) {
    return insert(BuildFounderGenome(seed, options));
}

GenomeId GenomeStorage::insert(evolution::genome::GenomeT genome_obj) {
    if (genome_obj.immunity) EnsureImmunityGenes(genome_obj);
    // The genome is authoritative and TraitsCache is only a packed hot-path
    // projection. Always rebuild it at the storage boundary so imported cohorts
    // and descendants cannot retain values produced by an obsolete derivation.
    genome_obj.cached.reset();
    const auto traits = ComputeDerivedTraits(genome_obj);
    genome_obj.cached =
        std::make_unique<evolution::genome::TraitsCacheT>(MakeTraitsCache(traits));

    genome_obj.id = 0;
    auto zero_buffer = PackGenome(genome_obj);
    const GenomeId hash = HashGenomeBuffer(
        std::span{zero_buffer.data(), zero_buffer.size()});
    genome_obj.id = hash;

    auto final_buffer = PackGenome(genome_obj);
    return insert_buffer(std::move(final_buffer));
}

const evolution::genome::Genome* GenomeStorage::get(GenomeId id) const noexcept {
    const auto it = genomes_.find(id);
    if (it == genomes_.end()) {
        return nullptr;
    }
    return flatbuffers::GetRoot<evolution::genome::Genome>(it->second.data());
}

std::span<const std::uint8_t> GenomeStorage::serialized(GenomeId id) const noexcept {
    const auto it = genomes_.find(id);
    if (it == genomes_.end()) {
        return {};
    }
    return std::span<const std::uint8_t>{it->second.data(), it->second.size()};
}

bool GenomeStorage::contains(GenomeId id) const noexcept {
    return genomes_.find(id) != genomes_.end();
}

std::vector<GenomeId> GenomeStorage::ids() const {
    return insertion_order_;
}

std::size_t GenomeStorage::export_genomes(const std::filesystem::path& path,
                                          std::span<const GenomeId> ids) const {
    if (path.has_parent_path()) {
        std::filesystem::create_directories(path.parent_path());
    }
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    if (!out) {
        throw std::runtime_error("failed to open genome cohort for writing: " + path.string());
    }

    out.write(kCohortMagic.data(), static_cast<std::streamsize>(kCohortMagic.size()));
    WriteU32(out, kCohortVersion);
    WriteU64(out, static_cast<std::uint64_t>(ids.size()));
    for (GenomeId id : ids) {
        const auto buffer = serialized(id);
        if (buffer.empty()) {
            throw std::runtime_error("cannot export missing genome id " + std::to_string(id));
        }
        WriteU64(out, id);
        WriteU64(out, static_cast<std::uint64_t>(buffer.size()));
        out.write(reinterpret_cast<const char*>(buffer.data()),
                  static_cast<std::streamsize>(buffer.size()));
        if (!out) {
            throw std::runtime_error("failed while writing genome cohort: " + path.string());
        }
    }
    return ids.size();
}

std::vector<GenomeId> GenomeStorage::import_genomes(const std::filesystem::path& path,
                                                    std::size_t max_count) {
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        throw std::runtime_error("failed to open genome cohort for reading: " + path.string());
    }

    std::array<char, kCohortMagic.size()> magic{};
    in.read(magic.data(), static_cast<std::streamsize>(magic.size()));
    if (!in || magic != kCohortMagic) {
        throw std::runtime_error("invalid genome cohort magic: " + path.string());
    }
    const std::uint32_t version = ReadU32(in);
    if (version != kCohortVersion) {
        throw std::runtime_error("unsupported genome cohort version " + std::to_string(version));
    }

    const std::uint64_t file_count = ReadU64(in);
    const std::uint64_t import_count =
        max_count == 0
            ? file_count
            : std::min<std::uint64_t>(file_count, static_cast<std::uint64_t>(max_count));
    std::vector<GenomeId> imported;
    imported.reserve(static_cast<std::size_t>(import_count));

    for (std::uint64_t i = 0; i < file_count; ++i) {
        [[maybe_unused]] const GenomeId stored_id = ReadU64(in);
        const std::uint64_t size = ReadU64(in);
        if (size == 0 || size > static_cast<std::uint64_t>(std::numeric_limits<std::uint32_t>::max())) {
            throw std::runtime_error("invalid genome buffer size in cohort: " + path.string());
        }
        std::vector<std::uint8_t> bytes(static_cast<std::size_t>(size));
        in.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
        if (!in) {
            throw std::runtime_error("truncated genome buffer in cohort: " + path.string());
        }
        if (i >= import_count) {
            continue;
        }
        flatbuffers::Verifier verifier(bytes.data(), bytes.size());
        if (!evolution::genome::VerifyGenomeBuffer(verifier)) {
            throw std::runtime_error("invalid serialized genome in cohort: " + path.string());
        }
        const auto* genome = flatbuffers::GetRoot<evolution::genome::Genome>(bytes.data());
        std::unique_ptr<evolution::genome::GenomeT> genome_obj(genome->UnPack());
        imported.push_back(insert(std::move(*genome_obj)));
    }
    return imported;
}

GenomeId GenomeStorage::insert_buffer(Buffer buffer) {
    const auto* genome = flatbuffers::GetRoot<evolution::genome::Genome>(buffer.data());
    const GenomeId id = genome->id();
    const auto [it, inserted] = genomes_.insert_or_assign(id, std::move(buffer));
    if (inserted) {
        insertion_order_.push_back(id);
    }
    (void)it;
    return id;
}

}  // namespace evolution::genetics

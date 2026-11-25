#pragma once

#include <cstdint>

#include "evolution/genetics/genome_storage.h"
#include "genome_generated.h"

namespace evolution::genetics {

/// Builds a random founder genome from `seed`: body, body plan, brain (AffinityBrain or legacy
/// MLP/NEAT/EvoRnn modules with foraging priors), mate preference net, mutator and life stages.
/// A pure function of its arguments; GenomeStorage::create_random stores the result.
[[nodiscard]] evolution::genome::GenomeT BuildFounderGenome(std::uint64_t seed, FounderPriorOptions options);

}  // namespace evolution::genetics

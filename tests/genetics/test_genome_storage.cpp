#include <filesystem>
#include <span>

#include <gtest/gtest.h>

#include "evolution/genetics/derived_traits.h"
#include "evolution/genetics/genome_storage.h"

using namespace evolution::genetics;

TEST(GenomeStorage, ExportImportCohortRoundTripPreservesCanonicalIds) {
    GenomeStorage source;
    const GenomeId first = source.create_random(101);
    const GenomeId second = source.create_random(202);
    ASSERT_NE(first, second);

    const std::filesystem::path path =
        std::filesystem::temp_directory_path() / "evolution_genome_storage_roundtrip.evgcohort";
    const GenomeId ids[] = {first, second};
    ASSERT_EQ(source.export_genomes(path, std::span<const GenomeId>{ids, 2}), 2U);

    GenomeStorage imported;
    const std::vector<GenomeId> loaded = imported.import_genomes(path);
    ASSERT_EQ(loaded.size(), 2U);
    EXPECT_EQ(loaded[0], first);
    EXPECT_EQ(loaded[1], second);
    ASSERT_NE(imported.get(first), nullptr);
    ASSERT_NE(imported.get(second), nullptr);
    EXPECT_EQ(imported.serialized(first).size(), source.serialized(first).size());
    EXPECT_EQ(imported.serialized(second).size(), source.serialized(second).size());

    std::filesystem::remove(path);
}

TEST(GenomeStorage, ImportCohortHonorsMaxCount) {
    GenomeStorage source;
    const GenomeId first = source.create_random(303);
    const GenomeId second = source.create_random(404);

    const std::filesystem::path path =
        std::filesystem::temp_directory_path() / "evolution_genome_storage_max_count.evgcohort";
    const GenomeId ids[] = {first, second};
    ASSERT_EQ(source.export_genomes(path, std::span<const GenomeId>{ids, 2}), 2U);

    GenomeStorage imported;
    const std::vector<GenomeId> loaded = imported.import_genomes(path, 1);
    ASSERT_EQ(loaded.size(), 1U);
    EXPECT_EQ(loaded[0], first);
    EXPECT_TRUE(imported.contains(first));
    EXPECT_FALSE(imported.contains(second));

    std::filesystem::remove(path);
}

TEST(GenomeStorage, InsertRegeneratesDerivedTraitCacheFromGenomeAuthority) {
    GenomeStorage source;
    const GenomeId source_id = source.create_random(0xCA43EULL);
    const auto* source_genome = source.get(source_id);
    ASSERT_NE(source_genome, nullptr);
    auto native = source_genome->UnPack();
    ASSERT_NE(native, nullptr);

    const DerivedTraits expected = ComputeDerivedTraits(*native);
    ASSERT_NE(native->cached, nullptr);
    native->cached->mass = 999.0F;
    native->cached->basal_rate = 999.0F;
    native->cached->brain_cost = 999.0F;

    GenomeStorage destination;
    const GenomeId inserted_id = destination.insert(std::move(*native));
    const auto* inserted = destination.get(inserted_id);
    ASSERT_NE(inserted, nullptr);
    ASSERT_NE(inserted->cached(), nullptr);
    EXPECT_FLOAT_EQ(inserted->cached()->mass(), static_cast<float>(expected.mass));
    EXPECT_FLOAT_EQ(inserted->cached()->basal_rate(),
                    static_cast<float>(expected.basal_rate));
    EXPECT_FLOAT_EQ(inserted->cached()->brain_cost(),
                    static_cast<float>(expected.brain_cost));
    EXPECT_NE(inserted->cached()->basal_rate(), 999.0F);
}

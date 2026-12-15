#include <catch2/catch_test_macros.hpp>
#include <filesystem>

#include "../common.hpp"
#include "ssembl/catalog.hpp"

using namespace ssembl;
using test::db;

TEST_CASE("category names parse in singular, plural and common aliases", "[catalog]") {
    CHECK(categoryFromString("CPU") == Category::Cpu);
    CHECK(categoryFromString("gpus") == Category::Gpu);
    CHECK(categoryFromString("board") == Category::Motherboard);
    CHECK(categoryFromString("RAM") == Category::Memory);
    CHECK(categoryFromString("ssd") == Category::Storage);
    CHECK(categoryFromString("psu") == Category::Psu);
    CHECK(categoryFromString("cases") == Category::Case);
    CHECK(categoryFromString("cooler") == Category::Cooler);
    CHECK_FALSE(categoryFromString("monitor").has_value());
}

TEST_CASE("every part has a category, a perf score and a spec line", "[catalog]") {
    for (auto c : kAllCategories) {
        db().forEach(c, [&](const PartBase& p) {
            INFO(p.id);
            CHECK(categoryOf(db(), p.id) == c);
            CHECK(partScore(p, c) >= 0);
            CHECK_FALSE(keySpecs(p, c).empty());
        });
    }
    CHECK_FALSE(categoryOf(db(), "no-such-part").has_value());
}

TEST_CASE("faster GPUs score higher in the catalog sort", "[catalog]") {
    CHECK(partScore(*db().gpu("rtx-5090"), Category::Gpu) > partScore(*db().gpu("rtx-5060"), Category::Gpu));
    CHECK(partScore(*db().cpu("amd-ryzen-7-9800x3d"), Category::Cpu) >
          partScore(*db().cpu("intel-core-i5-12400f"), Category::Cpu));
}

TEST_CASE("the executable folder is found from an absolute path", "[database]") {
    const auto here = Database::executableDir(nullptr);
    CHECK(std::filesystem::exists(here));
}

TEST_CASE("an explicit data folder that does not exist is an error", "[database]") {
    CHECK_THROWS_AS(Database::findDataDir("/definitely/not/here"), DataError);
    CHECK(Database::findDataDir(SSEMBL_TEST_DATA_DIR) == std::filesystem::path(SSEMBL_TEST_DATA_DIR));
}

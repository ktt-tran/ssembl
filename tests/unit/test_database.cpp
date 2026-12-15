#include <catch2/catch_test_macros.hpp>
#include <filesystem>
#include <fstream>

#include "../common.hpp"

using namespace ssembl;
using ssembl::test::db;

TEST_CASE("catalog loads every category from the datasheet import", "[database]") {
    const Database& d = db();
    CHECK(d.cpus.size() >= 25);
    CHECK(d.gpus.size() >= 20);
    CHECK(d.motherboards.size() >= 20);
    CHECK(d.memory.size() >= 8);
    CHECK(d.storage.size() >= 15);
    CHECK(d.psus.size() >= 15);
    CHECK(d.cases.size() >= 18);
    CHECK(d.coolers.size() >= 20);
    CHECK(d.games.size() >= 13);  // 12 titles + suite (FR-PERF-2)
    CHECK(d.pricesAsOf == "2026-12-15");
    CHECK(d.validate().empty());
}

TEST_CASE("lookups by id and category", "[database]") {
    const Database& d = db();
    const Cpu* c = d.cpu("amd-ryzen-7-9800x3d");
    REQUIRE(c);
    CHECK(c->socket == "AM5");
    CHECK(c->gamingIndex == 100);
    CHECK(c->x3d);
    CHECK(d.part(Category::Gpu, "rtx-5090") == d.gpu("rtx-5090"));
    CHECK(d.cpu("does-not-exist") == nullptr);
    CHECK(d.count(Category::Case) == d.cases.size());
}

TEST_CASE("rumored parts are excluded from the buildable catalog", "[database]") {
    for (const auto& c : db().cpus) CHECK(c.socket != "LGA1954");
    for (const auto& g : db().gpus) CHECK(g.model.find("Super (") == std::string::npos);
}

TEST_CASE("every record carries a data-quality tag and a dated price", "[database]") {
    for (Category c : kAllCategories)
        db().forEach(c, [](const PartBase& p) {
            CHECK_FALSE(p.price.asOf.empty());
            CHECK(p.price.usd > 0);
        });
    // fields marked estimated are reported per record
    const Cooler* pa = db().cooler("thermalright-peerless-assassin-120-se");
    REQUIRE(pa);
    CHECK(pa->isEstimated("rth_c_per_w"));
}

TEST_CASE("loading a missing data folder fails with a reason", "[database]") {
    CHECK_THROWS_AS(Database::load("/nonexistent/ssembl-data"), DataError);
    CHECK_THROWS_AS(Database::findDataDir("/nonexistent/ssembl-data"), DataError);
}

TEST_CASE("invalid catalog JSON is refused (NFR-8)", "[database]") {
    namespace fs = std::filesystem;
    const fs::path tmp = fs::temp_directory_path() / "ssembl-bad-data";
    fs::remove_all(tmp);
    fs::copy(SSEMBL_TEST_DATA_DIR, tmp, fs::copy_options::recursive);
    {
        std::ofstream f(tmp / "catalog" / "gpus.json");
        f << "{ \"schema_version\": 1, \"items\": [ { \"id\": \"x\" } ] }";
    }
    CHECK_THROWS_AS(Database::load(tmp), DataError);
    fs::remove_all(tmp);
}

TEST_CASE(".ssembl files round-trip", "[build]") {
    Build a = test::baseBuild();
    a.extraFans = 2;
    a.budgetUsd = 2500;
    a.radiatorPosition = "top";
    Build b = test::baseBuild();
    b.name = "Second";
    b.gpu.clear();
    const auto text = buildsToJson({a, b});
    const auto back = buildsFromJson(text);
    REQUIRE(back.size() == 2);
    CHECK(back[0] == a);
    CHECK(back[1] == b);
}

TEST_CASE(".ssembl loading fails gracefully", "[build]") {
    CHECK_THROWS_AS(buildsFromJson("not json"), DataError);
    CHECK_THROWS_AS(buildsFromJson(R"({"schema_version": 99, "builds": []})"), DataError);
    // unknown part ids load fine and are reported, not crashed on (FR-BLD-3)
    auto v = buildsFromJson(R"({"schema_version": 1, "builds": [{"name": "Old", "cpu": "amd-ryzen-9-1990x"}]})");
    REQUIRE(v.size() == 1);
    const ResolvedBuild rb = resolve(v[0], db());
    CHECK(rb.cpu == nullptr);
    REQUIRE(rb.unknownIds.size() == 1);
    CHECK(rb.unknownIds[0] == "amd-ryzen-9-1990x");
}

TEST_CASE("bundled box cooler is used when no cooler is selected", "[build]") {
    Build b = test::baseBuild();
    b.cpu = "amd-ryzen-5-7600";
    b.cooler.clear();
    const ResolvedBuild rb = resolve(b, db());
    REQUIRE(rb.boxCooler);
    CHECK(rb.boxCooler->name == "AMD Wraith Stealth");
}

TEST_CASE("presets load and are all compatible", "[build][presets]") {
    const auto ps = loadPresets(db());
    REQUIRE(ps.size() == 6);
    RuleEngine re(db());
    for (const auto& p : ps) {
        INFO(p.name);
        CHECK(re.check(p).valid());
    }
}

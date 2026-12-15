// Golden accuracy tests (PRD NFR-7, plan section 8).
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <cmath>
#include <fstream>
#include <nlohmann/json.hpp>

#include "../common.hpp"

using namespace ssembl;
using nlohmann::json;
using ssembl::test::db;

namespace {

Build fromBase(const json& base, const json& over) {
    json j = base;
    for (auto it = over.begin(); it != over.end(); ++it) j[it.key()] = it.value();
    j["name"] = "golden";
    json doc{{"schema_version", 1}, {"builds", json::array({j})}};
    return buildsFromJson(doc.dump()).at(0);
}

Scenario scen(const json& c) {
    Scenario sc;
    sc.res = *resolutionFromString(c.value("res", "1440p"));
    sc.games = {"suite"};
    return sc;
}

}  // namespace

TEST_CASE("GPU-bound golden set: every GPU reproduces its suite averages", "[golden]") {
    Simulator s(db());
    for (const auto& g : db().gpus)
        for (bool rt : {false, true})
            for (Resolution r : kAllResolutions) {
                Build b = test::baseBuild();
                b.gpu = g.id;
                b.psu = "lian-li-rs1200g";
                b.cooler = "noctua-nh-d15-g2";
                Scenario sc;
                sc.res = r;
                sc.rayTracing = rt;
                sc.games = {"suite"};
                const double ref = rt ? g.fpsRt.at(r) : g.fpsRaster.at(r);
                INFO(g.id << " " << toString(r) << (rt ? " RT" : ""));
                CHECK(s.run(b, sc).suite.fps == Catch::Approx(ref).epsilon(0.05));
            }
}

TEST_CASE("golden review cases", "[golden]") {
    std::ifstream f(SSEMBL_TEST_GOLDEN);
    REQUIRE(f);
    const json doc = json::parse(f);
    const json& base = doc["base"];
    Simulator s(db());
    RuleEngine re(db());
    for (const auto& c : doc["cases"]) {
        const std::string kind = c["kind"];
        INFO(c["name"].get<std::string>() << " (" << c["source"].get<std::string>() << ")");
        const Scenario sc = scen(c);
        if (kind == "fps") {
            const Build b = fromBase(base, c.value("override", json::object()));
            CHECK(re.check(b).valid());
            const double fps = s.run(b, sc).suite.fps;
            const double exp = c["expected"];
            CHECK(std::abs(fps / exp - 1.0) <= c["tolerance"].get<double>());
        } else if (kind == "cpu_ratio" || kind == "fps_ratio") {
            const Build a = fromBase(base, c["a"]);
            const Build b = fromBase(base, c["b"]);
            CHECK(re.check(a).valid());
            CHECK(re.check(b).valid());
            const auto ra = s.run(a, sc).suite;
            const auto rb = s.run(b, sc).suite;
            const double ratio = kind == "cpu_ratio" ? ra.cpuFps / rb.cpuFps : ra.fps / rb.fps;
            const double exp = c["expected"];
            UNSCOPED_INFO("model ratio " << ratio << " expected " << exp);
            CHECK(std::abs(ratio / exp - 1.0) <= c["tolerance"].get<double>());
        } else if (kind == "psu_min") {
            const Build b = fromBase(base, c.value("override", json::object()));
            const double minW = s.psuMinimum(resolve(b, db()));
            UNSCOPED_INFO("model PSU minimum " << minW);
            CHECK(minW >= c["expected"].get<double>());
            CHECK(minW <= c["max"].get<double>());
        } else if (kind == "cpu_temp") {
            const Build b = fromBase(base, c.value("override", json::object()));
            const double t = s.run(b, Scenario{}).thermal.cpuTempLoadC;
            UNSCOPED_INFO("model CPU temperature " << t);
            CHECK(std::abs(t - c["expected"].get<double>()) <= c["tolerance_c"].get<double>());
        } else {
            FAIL("unknown golden case kind " << kind);
        }
    }
}

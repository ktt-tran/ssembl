#include <catch2/catch_test_macros.hpp>

#include "../common.hpp"
#include "ssembl/optimizer.hpp"

using namespace ssembl;
using ssembl::test::db;

namespace {

void checkCandidate(const OptimizeCandidate& c, const OptimizeInput& in) {
    INFO(c.build.cpu << " + " << c.build.gpu);
    CHECK(RuleEngine(db()).check(c.build).valid());
    const SimResult r = Simulator(db()).run(c.build, in.scenario);
    CHECK(r.complete);
    CHECK(r.cost.totalUsd <= in.budgetUsd + 0.01);
    if (in.maxNoiseDba > 0) CHECK(r.noise.dba <= in.maxNoiseDba);
    if (in.maxPeakPowerW > 0) CHECK(r.power.peakW <= in.maxPeakPowerW);
    if (in.minMemoryGb > 0) CHECK(r.memory.totalGb >= in.minMemoryGb);
}

}  // namespace

TEST_CASE("optimizer returns valid builds within budget, best first", "[optimizer]") {
    OptimizeInput in;
    in.budgetUsd = 2000;
    const OptimizeResult r = optimize(db(), in);
    REQUIRE(r.found);
    checkCandidate(r.best, in);
    CHECK(r.evaluated > 100);
    CHECK_FALSE(r.explanation.empty());
    CHECK_FALSE(r.limits.empty());
    REQUIRE(r.runnersUp.size() == 3);
    for (const auto& a : r.runnersUp) {
        checkCandidate(a, in);
        CHECK(a.objective <= r.best.objective);
        CHECK((a.build.cpu != r.best.build.cpu || a.build.gpu != r.best.build.gpu));
    }
}

TEST_CASE("optimizer beats or matches the presets at their own price", "[optimizer]") {
    // Each preset is a hand-made build; with its total as the budget the optimizer must do at least as well.
    const Simulator sim(db());
    for (const Build& p : loadPresets(db())) {
        Scenario sc;
        const SimResult pr = sim.run(p, sc);
        if (sc.workload != Workload::Gaming) continue;
        OptimizeInput in;
        in.budgetUsd = pr.cost.totalUsd;
        const OptimizeResult r = optimize(db(), in);
        INFO(p.name);
        REQUIRE(r.found);
        CHECK(r.best.targetScore >= pr.scores.gamingScenario - 1.0);
    }
}

TEST_CASE("optimizer honours constraints", "[optimizer]") {
    SECTION("required GPU and brands") {
        OptimizeInput in;
        in.budgetUsd = 2600;
        in.require[Category::Gpu] = "rtx-5070-ti";
        in.cpuBrand = "Intel";
        const OptimizeResult r = optimize(db(), in);
        REQUIRE(r.found);
        CHECK(r.best.build.gpu == "rtx-5070-ti");
        CHECK(db().cpu(r.best.build.cpu)->brand == "Intel");
        for (const auto& a : r.runnersUp) CHECK(a.build.gpu == "rtx-5070-ti");
    }
    SECTION("GPU brand and excluded parts") {
        OptimizeInput in;
        in.budgetUsd = 2200;
        in.gpuBrand = "AMD";
        in.exclude = {"rx-9070-xt"};
        const OptimizeResult r = optimize(db(), in);
        REQUIRE(r.found);
        CHECK(db().gpu(r.best.build.gpu)->brand == "AMD");
        CHECK(r.best.build.gpu != "rx-9070-xt");
    }
    SECTION("noise, power and memory limits") {
        OptimizeInput in;
        in.budgetUsd = 3000;
        in.maxNoiseDba = 38;
        in.maxPeakPowerW = 450;
        in.minMemoryGb = 64;
        const OptimizeResult r = optimize(db(), in);
        REQUIRE(r.found);
        checkCandidate(r.best, in);
    }
    SECTION("rendering prefers multithread performance") {
        OptimizeInput g, w;
        g.budgetUsd = w.budgetUsd = 3000;
        w.scenario.workload = Workload::Rendering;
        const auto rg = optimize(db(), g), rw = optimize(db(), w);
        REQUIRE((rg.found && rw.found));
        CHECK(db().cpu(rw.best.build.cpu)->mtScore >= db().cpu(rg.best.build.cpu)->mtScore);
    }
    SECTION("integrated graphics allowed") {
        OptimizeInput in;
        in.budgetUsd = 1400;
        in.requireGpu = false;
        in.scenario.workload = Workload::Rendering;
        const OptimizeResult r = optimize(db(), in);
        REQUIRE(r.found);
        checkCandidate(r.best, in);
    }
    SECTION("impossible constraints") {
        OptimizeInput in;
        in.budgetUsd = 400;
        CHECK_FALSE(optimize(db(), in).found);
        in.budgetUsd = 3000;
        in.cpuBrand = "Qualcomm";
        const OptimizeResult r = optimize(db(), in);
        CHECK_FALSE(r.found);
        CHECK_FALSE(r.explanation.empty());
    }
}

TEST_CASE("a larger budget never scores lower", "[optimizer]") {
    double last = -1e9;
    for (double b : {1500.0, 2000.0, 3000.0, 4500.0}) {
        OptimizeInput in;
        in.budgetUsd = b;
        in.runnersUp = 0;
        const OptimizeResult r = optimize(db(), in);
        REQUIRE(r.found);
        INFO(b);
        CHECK(r.best.targetScore >= last - 0.5);
        last = r.best.targetScore;
    }
}

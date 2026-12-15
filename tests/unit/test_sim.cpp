#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <chrono>

#include "../common.hpp"

using namespace ssembl;
using Catch::Approx;
using ssembl::test::baseBuild;
using ssembl::test::db;

TEST_CASE("soft-min is below both inputs and approaches the smaller one", "[sim]") {
    Simulator s(db());
    CHECK(s.softmin(100, 100) < 100);
    CHECK(s.softmin(100, 1000) == Approx(100).epsilon(0.001));
    CHECK(s.softmin(100, 150) < 100);
    CHECK(s.softmin(100, 150) > 90);
    CHECK(s.softmin(0, 100) == 0);
}

TEST_CASE("GPU suite data is reproduced with the reference CPU", "[sim]") {
    Simulator s(db());
    Build b = baseBuild();
    Scenario sc;
    sc.games = {"suite"};
    for (Resolution r : kAllResolutions) {
        sc.res = r;
        const double fps = s.run(b, sc).suite.fps;
        CHECK(fps == Approx(db().gpu("rtx-5070-ti")->fpsRaster.at(r)).epsilon(0.01));
    }
}

TEST_CASE("resolution does not change CPU-limited fps (gap compression)", "[sim]") {
    Simulator s(db());
    const Build b = baseBuild();
    const ResolvedBuild rb = resolve(b, db());
    const MemoryConfig mem = memoryConfig(rb, db());
    const Game& g = *db().game("cyberpunk-2077");
    Scenario a, c;
    a.res = Resolution::R1080p;
    c.res = Resolution::R4K;
    CHECK(s.cpuLimitedFps(*rb.cpu, mem, g, a) == Approx(s.cpuLimitedFps(*rb.cpu, mem, g, c)));
    CHECK(s.gpuLimitedFps(*rb.gpu, rb, g, a) > s.gpuLimitedFps(*rb.gpu, rb, g, c));
}

TEST_CASE("scenario modifiers move fps in the right direction", "[sim]") {
    Simulator s(db());
    const Build b = baseBuild();
    Scenario base;
    base.games = {"cyberpunk-2077"};
    auto fps = [&](const Scenario& sc) { return s.run(b, sc).games.at(1).fps; };
    const double f0 = fps(base);
    Scenario rt = base;
    rt.rayTracing = true;
    CHECK(fps(rt) < f0);
    Scenario up = base;
    up.upscaling = Upscaling::Performance;
    CHECK(fps(up) > f0);
    Scenario med = base;
    med.quality = Quality::Medium;
    CHECK(fps(med) > f0);
    Scenario fg = base;
    fg.frameGen = 4;
    const auto r = s.run(b, fg).games.at(1);
    CHECK(r.displayedFps > r.fps * 3);  // MFG on Blackwell
    CHECK(r.frameGenLatencyMs > 0);
    CHECK(r.fps == Approx(f0));  // rendered fps unchanged
}

TEST_CASE("frame generation is capped by the GPU", "[sim]") {
    Simulator s(db());
    Build b = baseBuild();
    b.gpu = "rx-9070-xt";  // FSR frame generation: 2x
    Scenario sc;
    sc.frameGen = 4;
    sc.games = {"suite"};
    const auto r = s.run(b, sc).suite;
    CHECK(r.displayedFps == Approx(r.fps * 2 * db().calib.frameGenEfficiency));
}

TEST_CASE("VRAM shortfall penalises 8 GB cards at 4K", "[sim]") {
    Simulator s(db());
    Build b = baseBuild();
    b.gpu = "rtx-5060-ti-8gb";
    Scenario sc;
    sc.res = Resolution::R4K;
    sc.games = {"alan-wake-2"};
    const auto r = s.run(b, sc).games.at(1);
    CHECK(r.vramShort);
    b.gpu = "rtx-5060-ti-16gb";
    CHECK_FALSE(s.run(b, sc).games.at(1).vramShort);
}

TEST_CASE("X3D CPUs gain in cache-sensitive games", "[sim]") {
    Simulator s(db());
    const auto& d = db();
    Build x3d = baseBuild();
    Build plain = baseBuild();
    plain.cpu = "amd-ryzen-9-9950x";
    Scenario sc;
    const MemoryConfig mem = memoryConfig(resolve(x3d, d), d);
    const double rx = s.cpuLimitedFps(*d.cpu(x3d.cpu), mem, *d.game("msfs-2024"), sc) /
                      s.cpuLimitedFps(*d.cpu(plain.cpu), mem, *d.game("msfs-2024"), sc);
    const double ra = s.cpuLimitedFps(*d.cpu(x3d.cpu), mem, *d.game("alan-wake-2"), sc) /
                      s.cpuLimitedFps(*d.cpu(plain.cpu), mem, *d.game("alan-wake-2"), sc);
    CHECK(rx > ra);
}

TEST_CASE("every number has an explanation trace", "[sim]") {
    const auto r = Simulator(db()).run(baseBuild(), Scenario{});
    for (const auto& g : r.games) {
        INFO(g.name);
        CHECK(g.trace.size() >= 3);
        CHECK(g.fpsLo < g.fps);
        CHECK(g.fpsHi > g.fps);
        CHECK(g.low1 < g.fps);
    }
    CHECK_FALSE(r.power.trace.empty());
    CHECK_FALSE(r.thermal.trace.empty());
    CHECK_FALSE(r.noise.trace.empty());
}

TEST_CASE("power model follows the PRD formula", "[sim][power]") {
    Simulator s(db());
    Build b = baseBuild();
    b.gpu = "rtx-5090";
    b.psu = "lian-li-rs1200g";
    const ResolvedBuild rb = resolve(b, db());
    double peak = 0;
    const double minW = s.psuMinimum(rb, &peak);
    CHECK(peak > 575 + 162 + 75);
    CHECK(minW >= 1000);  // never below the vendor recommendation
    CHECK(static_cast<int>(minW) % 50 == 0);
    const auto r = s.run(b, Scenario{});
    CHECK(r.power.gamingW < r.power.peakW);
    CHECK(r.power.wallGamingW > r.power.gamingW);
    CHECK(r.power.yearlyCostUsd > 0);
}

TEST_CASE("thermal model throttles weak coolers on hot CPUs", "[sim][thermal]") {
    Simulator s(db());
    Build b = baseBuild();
    b.cpu = "intel-core-i9-14900k";
    b.motherboard = "asrock-z790-taichi-lite";
    b.cooler = "id-cooling-se-214-xt-argb";
    const auto weak = s.run(b, Scenario{});
    CHECK(weak.thermal.throttles);
    CHECK(weak.thermal.mtPerfFactor < 1);
    CHECK(weak.thermal.cpuTempLoadC == Approx(100));
    b.cooler = "arctic-liquid-freezer-iii-360";
    const auto strong = s.run(b, Scenario{});
    CHECK(strong.thermal.mtPerfFactor > weak.thermal.mtPerfFactor);
    CHECK(strong.workstation.mtScore > weak.workstation.mtScore);
}

TEST_CASE("higher ambient raises CPU temperature", "[sim][thermal]") {
    Simulator s(db());
    Scenario cool, hot;
    hot.ambientC = 32;
    CHECK(s.run(baseBuild(), hot).thermal.cpuTempGamingC > s.run(baseBuild(), cool).thermal.cpuTempGamingC + 9);
}

TEST_CASE("noise is a logarithmic sum", "[sim][noise]") {
    const auto r = Simulator(db()).run(baseBuild(), Scenario{});
    CHECK(r.noise.dba > 30);
    CHECK(r.noise.dba < 50);
    CHECK_FALSE(r.noise.label.empty());
}

TEST_CASE("storage load-time multipliers", "[sim][storage]") {
    Simulator s(db());
    Build b = baseBuild();
    CHECK(s.run(b, Scenario{}).storage.loadMultiplier == Approx(1.0));
    b.storage = {"samsung-9100-pro-2tb"};
    CHECK(s.run(b, Scenario{}).storage.loadMultiplier == Approx(0.96));
    b.motherboard = "msi-pro-a620m-e";  // no Gen5 M.2: runs at Gen4
    CHECK(s.run(b, Scenario{}).storage.loadMultiplier == Approx(1.0));
    b.storage = {"seagate-ironwolf-8tb"};
    CHECK(s.run(b, Scenario{}).storage.loadMultiplier > 2);
}

TEST_CASE("cost sums dated part prices", "[sim][cost]") {
    Build b = baseBuild();
    b.budgetUsd = 2000;
    const auto r = Simulator(db()).run(b, Scenario{});
    double sum = 0;
    for (const auto& l : r.cost.lines) {
        sum += l.usd;
        CHECK_FALSE(l.asOf.empty());
    }
    CHECK(r.cost.totalUsd == Approx(sum));
    CHECK(r.cost.overBudgetUsd == Approx(sum - 2000));
    CHECK(r.cost.usdPerFps > 0);
}

TEST_CASE("scores are 0-100 and tiers are assigned", "[sim][score]") {
    for (const auto& p : loadPresets(db())) {
        const auto r = Simulator(db()).run(p, Scenario{});
        INFO(p.name);
        for (double v : {r.scores.gaming[0], r.scores.gaming[1], r.scores.gaming[2], r.scores.workstation,
                         r.scores.value, r.scores.efficiency, r.scores.thermals, r.scores.upgradeability,
                         r.scores.overall}) {
            CHECK(v >= 0);
            CHECK(v <= 100);
        }
        CHECK_FALSE(r.scores.tier.empty());
        CHECK(r.complete);
    }
}

TEST_CASE("property: a faster GPU in the same family never lowers fps", "[sim][property]") {
    Simulator s(db());
    const std::vector<std::vector<std::string>> families = {
        {"rtx-5050", "rtx-5060", "rtx-5060-ti-16gb", "rtx-5070", "rtx-5070-ti", "rtx-5080", "rtx-5090"},
        {"rx-9060-xt-8gb", "rx-9060-xt-16gb", "rx-9070", "rx-9070-xt"}};
    for (Resolution res : kAllResolutions)
        for (const auto& fam : families) {
            double prev = 0;
            for (const auto& id : fam) {
                Build b = baseBuild();
                b.gpu = id;
                b.psu = "lian-li-rs1200g";
                Scenario sc;
                sc.res = res;
                sc.games = {"suite"};
                const double f = s.run(b, sc).suite.fps;
                INFO(id << " at " << toString(res));
                CHECK(f >= prev - 0.01);
                prev = f;
            }
        }
}

TEST_CASE("incomplete builds simulate what they can", "[sim]") {
    Build b;
    b.cpu = "amd-ryzen-7-9800x3d";
    b.gpu = "rtx-5080";
    const auto r = Simulator(db()).run(b, Scenario{});
    CHECK_FALSE(r.complete);
    CHECK_FALSE(r.missing.empty());
    CHECK(r.suite.fps > 0);
}

TEST_CASE("re-simulation is fast (NFR-3: < 50 ms)", "[sim][perf]") {
    Simulator s(db());
    const Build b = baseBuild();
    const auto t0 = std::chrono::steady_clock::now();
    for (int i = 0; i < 20; ++i) (void)s.run(b, Scenario{});
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count() / 20;
    CHECK(ms < 50);
}

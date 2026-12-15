#include <catch2/catch_test_macros.hpp>
#include <nlohmann/json.hpp>

#include "../common.hpp"

using namespace ssembl;
using ssembl::test::baseBuild;
using ssembl::test::db;

TEST_CASE("advisor flags a CPU-bound build and suggests a CPU upgrade", "[advisor]") {
    Build b = baseBuild();
    b.cpu = "amd-ryzen-5-7600";
    b.gpu = "rtx-5090";
    b.psu = "lian-li-rs1200g";
    Scenario sc;
    sc.res = Resolution::R1080p;
    const Advice a = Advisor(db()).advise(b, sc);
    bool cpuBound = false;
    for (const auto& s : a.balance)
        if (s.title.find("CPU-limited") != std::string::npos) cpuBound = true;
    CHECK(cpuBound);
    bool cpuUpgrade = false;
    for (const auto& u : a.upgrades)
        if (u.slot == Category::Cpu && u.deltaScore > 0 && u.deltaUsd > 0) cpuUpgrade = true;
    CHECK(cpuUpgrade);
}

TEST_CASE("advisor ranks upgrades by score per dollar", "[advisor]") {
    const auto ups = Advisor(db()).searchSlot(baseBuild(), Scenario{}, Category::Gpu);
    double prev = 1e9;
    for (const auto& u : ups) {
        if (u.kind != "upgrade") continue;
        CHECK(u.scorePer100 <= prev + 1e-9);
        prev = u.scorePer100;
        CHECK(u.deltaUsd > 0);
    }
}

TEST_CASE("advisor suggestions keep the build compatible", "[advisor]") {
    RuleEngine re(db());
    const Advice a = Advisor(db()).advise(baseBuild(), Scenario{});
    for (const auto& u : a.upgrades) {
        INFO(u.title);
        CHECK(re.check(Advisor::apply(baseBuild(), u)).valid());
    }
}

TEST_CASE("every unbalanced preset gets advice or a verdict (M5 exit)", "[advisor]") {
    for (const auto& p : loadPresets(db())) {
        const Advice a = Advisor(db()).advise(p, Scenario{});
        INFO(p.name);
        CHECK_FALSE(a.verdict.empty());
        CHECK((!a.balance.empty() || !a.upgrades.empty() || a.verdict.find("Well balanced") != std::string::npos));
    }
}

TEST_CASE("wizard finds a valid build within budget", "[advisor][wizard]") {
    for (double budget : {1500.0, 2500.0}) {
        WizardInput in;
        in.budgetUsd = budget;
        const WizardResult w = runWizard(db(), in);
        REQUIRE(w.found);
        CHECK(RuleEngine(db()).check(w.build).valid());
        CHECK(Simulator(db()).run(w.build, Scenario{}).cost.totalUsd <= budget);
        CHECK_FALSE(w.explanation.empty());
    }
    WizardInput sff;
    sff.budgetUsd = 3000;
    sff.smallFormFactor = true;
    const WizardResult w = runWizard(db(), sff);
    REQUIRE(w.found);
    CHECK(db().motherboard(w.build.motherboard)->formFactor == "ITX");
    WizardInput tiny;
    tiny.budgetUsd = 300;
    CHECK_FALSE(runWizard(db(), tiny).found);
}

TEST_CASE("diff summary names cost and performance change", "[advisor]") {
    Build a = baseBuild();
    a.name = "A";
    Build b = baseBuild();
    b.name = "B";
    b.gpu = "rtx-5080";
    Scenario sc;
    Simulator s(db());
    const std::string d = diffSummary(db(), a, s.run(a, sc), b, s.run(b, sc), sc);
    CHECK(d.find("B costs $") == 0);
    CHECK(d.find("faster") != std::string::npos);
    CHECK(d.find("GPU") != std::string::npos);
}

TEST_CASE("reports render in every format", "[report]") {
    const auto presets = loadPresets(db());
    Scenario sc;
    std::vector<BuildReport> reps;
    for (size_t i = 0; i < 2; ++i) reps.push_back(makeReport(db(), presets[i], sc));
    const std::string md = toMarkdown(db(), reps, sc);
    CHECK(md.find("## Comparison") != std::string::npos);
    CHECK(md.find(presets[0].name) != std::string::npos);
    const std::string html = toHtml(db(), reps, sc);
    CHECK(html.rfind("<!DOCTYPE html>", 0) == 0);
    CHECK(html.find("<svg") != std::string::npos);
    const std::string csv = partsCsv(db(), {presets[0], presets[1]});
    CHECK(csv.rfind("build,category,part_id", 0) == 0);
    const auto j = nlohmann::json::parse(toJsonReport(db(), reps, sc));
    CHECK(j["builds"].size() == 2);
    CHECK(j["builds"][0]["games"].size() == db().games.size());
    CHECK_FALSE(shortSummary(reps[0], sc).empty());
}

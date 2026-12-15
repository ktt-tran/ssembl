#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include "../common.hpp"
#include "ssembl/prices.hpp"

using namespace ssembl;
using ssembl::test::baseBuild;
using ssembl::test::db;

TEST_CASE("price history loads and validates", "[prices]") {
    const auto& H = db().priceHistory;
    REQUIRE_FALSE(H.markets.empty());
    REQUIRE(H.markets.contains(Category::Gpu));
    CHECK(H.markets.at(Category::Gpu).monthlyPct > 0);
    CHECK(H.markets.at(Category::Gpu).outlook == "rising");
    CHECK(H.parts.contains("rtx-5070"));
    CHECK(db().validate().empty());
}

TEST_CASE("date helpers", "[prices]") {
    CHECK(addMonthsIso("2026-12-15", 3) == "2027-03-15");
    CHECK(addMonthsIso("2026-01-31", 1) == "2026-02-28");
    CHECK(addMonthsIso("2026-11", 1) == "2026-12-01");
    REQUIRE(daysFromIso("2026-12-15"));
    CHECK(*daysFromIso("2026-12-15") - *daysFromIso("2026-11-15") == 30);
    CHECK_FALSE(daysFromIso("soon"));
}

TEST_CASE("GPU trend: history, forecast and buy-now hint", "[prices]") {
    const Gpu& g = *db().gpu("rtx-5070");
    const PriceTrend t = priceTrend(db(), Category::Gpu, g, 3);
    REQUIRE(t.points.size() >= 3);
    CHECK(t.points.front().kind == "msrp");
    CHECK(t.points.front().usd == Catch::Approx(g.msrpUsd));
    CHECK(t.points.back().kind == "current");
    CHECK(t.points.back().usd == Catch::Approx(g.price.usd));
    for (size_t i = 1; i < t.points.size(); ++i) CHECK(t.points[i - 1].date <= t.points[i].date);
    REQUIRE(t.forecast.size() == 3);
    CHECK(t.forecast.back().usd > t.currentUsd);
    CHECK(t.forecast.back().usd == Catch::Approx(projectedPrice(db(), Category::Gpu, g, 3)));
    CHECK(t.recentFromData);
    CHECK(t.lowUsd > 0);
    CHECK(t.advice == PriceAdvice::BuyNow);
    CHECK(t.vsMsrp == Catch::Approx(g.price.usd / g.msrpUsd));
    CHECK_FALSE(t.detail.empty());
}

TEST_CASE("stable categories give no-rush advice and flat forecasts", "[prices]") {
    const Cpu& c = *db().cpu("amd-ryzen-7-9800x3d");
    const PriceTrend t = priceTrend(db(), Category::Cpu, c, 6);
    CHECK(t.advice == PriceAdvice::Neutral);
    CHECK(t.forecast.back().usd == Catch::Approx(c.price.usd));
    CHECK(projectedPrice(db(), Category::Cpu, c, 12) == Catch::Approx(c.price.usd));
    // the part's own falling price wins over a stable market
    CHECK_FALSE(t.recentFromData);
}

TEST_CASE("build price outlook and projected cost", "[prices]") {
    const Build b = baseBuild();
    const BuildPriceOutlook o = buildPriceOutlook(db(), b, 3);
    CHECK(o.parts.size() == 8);
    CHECK(o.laterUsd > o.nowUsd);  // GPU, memory and storage are rising
    CHECK(o.summary.find("more") != std::string::npos);

    const Simulator sim(db());
    Scenario now, later;
    later.priceMonthsAhead = 3;
    const CostResult c0 = sim.run(b, now).cost, c3 = sim.run(b, later).cost;
    CHECK(c0.monthsAhead == 0);
    CHECK(c0.todayUsd == Catch::Approx(c0.totalUsd));
    CHECK(c3.monthsAhead == 3);
    CHECK(c3.todayUsd == Catch::Approx(c0.totalUsd));
    CHECK(c3.totalUsd == Catch::Approx(o.laterUsd));
}

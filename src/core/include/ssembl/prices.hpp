// ssembl core: price history, trends and "wait vs buy" hints (FR-COST-4, US16).
//
// A part's history is its launch MSRP (from the catalog's msrp and release date), the dated points in
// data/prices/history.json, and the catalog's current price. The forecast extends the current price by
// the category's market drift (compounded monthly). Hints compare the part's own recent trend with
// the market outlook.
#pragma once

#include <optional>
#include <string>
#include <vector>

#include "ssembl/build.hpp"

namespace ssembl {

enum class PriceAdvice { BuyNow, Wait, Neutral };
std::string_view toString(PriceAdvice a);

struct PriceTrend {
    std::string partId, name;
    Category category = Category::Cpu;
    std::vector<PricePoint> points;    ///< history, oldest first; the last point is the current price
    std::vector<PricePoint> forecast;  ///< monthly projection after the current price
    double currentUsd = 0, msrpUsd = 0, vsMsrp = 0;
    double lowUsd = 0;                 ///< lowest street price in the history (MSRP excluded)
    std::string lowDate;
    double recentMonthlyPct = 0;       ///< the part's own change per month over its recent history
    bool recentFromData = false;       ///< false: no earlier street price, the market drift stands in
    double marketMonthlyPct = 0;
    std::string marketOutlook = "stable";
    PriceAdvice advice = PriceAdvice::Neutral;
    std::string headline;              ///< e.g. "Buy now: prices are rising"
    std::string detail;                ///< one or two sentences with the numbers
    std::string marketNote;
};

/// Days since 1970-01-01 for "YYYY-MM-DD" or "YYYY-MM" (day 1); nullopt when unparsable.
std::optional<long> daysFromIso(const std::string& iso);
/// ISO date `months` calendar months after `iso` (day clamped to 28).
std::string addMonthsIso(const std::string& iso, int months);

/// Price after `months` of market drift for the part's category (the current price when months <= 0).
double projectedPrice(const Database& db, Category c, const PartBase& p, int months);

PriceTrend priceTrend(const Database& db, Category c, const PartBase& p, int forecastMonths = 3);

struct BuildPriceOutlook {
    int months = 3;
    double nowUsd = 0, laterUsd = 0;
    std::vector<PriceTrend> parts;  ///< one per selected part, build order
    std::string summary;            ///< e.g. "Waiting 3 months would cost about $164 more (+6%) ..."
};

BuildPriceOutlook buildPriceOutlook(const Database& db, const Build& b, int months = 3);

}  // namespace ssembl

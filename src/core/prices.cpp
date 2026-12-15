#include "ssembl/prices.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <map>
#include <format>

namespace ssembl {

namespace chr = std::chrono;

std::string_view toString(PriceAdvice a) {
    switch (a) {
    case PriceAdvice::BuyNow: return "buy now";
    case PriceAdvice::Wait: return "wait";
    case PriceAdvice::Neutral: return "no rush";
    }
    return "no rush";
}

namespace {

std::optional<chr::year_month_day> parseIso(const std::string& iso) {
    int y = 0;
    unsigned m = 0, d = 1;
    if (iso.size() >= 10) {
        if (std::sscanf(iso.c_str(), "%d-%u-%u", &y, &m, &d) != 3) return std::nullopt;
    } else if (iso.size() >= 7) {
        if (std::sscanf(iso.c_str(), "%d-%u", &y, &m) != 2) return std::nullopt;
    } else {
        return std::nullopt;
    }
    const chr::year_month_day ymd{chr::year{y}, chr::month{m}, chr::day{d}};
    if (!ymd.ok()) return std::nullopt;
    return ymd;
}

std::string release(Category c, const PartBase& p) {
    if (c == Category::Cpu) return static_cast<const Cpu&>(p).release;
    if (c == Category::Gpu) return static_cast<const Gpu&>(p).release;
    return {};
}

std::string money(double v) { return std::format("${:.0f}", v); }

/// Category name inside a sentence: "GPU", "memory", "cooler".
std::string inSentence(Category c) {
    std::string s{toString(c)};
    if (c == Category::Cpu || c == Category::Gpu || c == Category::Psu) return s;
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
    return s;
}

/// "6.5" or "4": one decimal only when it matters.
std::string pct(double v) {
    const double r = std::round(std::abs(v) * 10.0) / 10.0;
    return std::abs(r - std::round(r)) < 0.05 ? std::format("{:.0f}", r) : std::format("{:.1f}", r);
}

const PriceMarket* market(const Database& db, Category c) {
    auto it = db.priceHistory.markets.find(c);
    return it == db.priceHistory.markets.end() ? nullptr : &it->second;
}

}  // namespace

std::optional<long> daysFromIso(const std::string& iso) {
    const auto ymd = parseIso(iso);
    if (!ymd) return std::nullopt;
    return static_cast<long>(chr::sys_days{*ymd}.time_since_epoch().count());
}

std::string addMonthsIso(const std::string& iso, int months) {
    auto ymd = parseIso(iso);
    if (!ymd) return iso;
    chr::year_month_day r = *ymd + chr::months{months};
    if (!r.ok()) r = r.year() / r.month() / chr::day{28};
    return std::format("{:04}-{:02}-{:02}", static_cast<int>(r.year()), static_cast<unsigned>(r.month()),
                       static_cast<unsigned>(r.day()));
}

double projectedPrice(const Database& db, Category c, const PartBase& p, int months) {
    if (months <= 0) return p.price.usd;
    const PriceMarket* m = market(db, c);
    const double pct = m ? m->monthlyPct : 0.0;
    return p.price.usd * std::pow(1.0 + pct / 100.0, months);
}

PriceTrend priceTrend(const Database& db, Category c, const PartBase& p, int forecastMonths) {
    PriceTrend t;
    t.partId = p.id;
    t.name = p.displayName();
    t.category = c;
    t.currentUsd = p.price.usd;
    t.msrpUsd = p.msrpUsd;
    t.vsMsrp = p.msrpUsd > 0 ? p.price.usd / p.msrpUsd : 0;

    // history: launch MSRP, data points, current price
    const std::string rel = release(c, p);
    bool haveMsrpPoint = false;
    if (auto it = db.priceHistory.parts.find(p.id); it != db.priceHistory.parts.end())
        for (const auto& pt : it->second) {
            if (pt.date >= p.price.asOf) continue;  // the catalog price is newer or the same observation
            t.points.push_back(pt);
            haveMsrpPoint = haveMsrpPoint || pt.kind == "msrp";
            if (pt.kind == "msrp" && t.msrpUsd <= 0) {
                t.msrpUsd = pt.usd;
                t.vsMsrp = p.price.usd / pt.usd;
            }
        }
    if (!haveMsrpPoint && p.msrpUsd > 0 && !rel.empty() && daysFromIso(rel)) {
        const std::string d = rel.size() == 7 ? rel + "-01" : rel;
        if (d < p.price.asOf) t.points.insert(t.points.begin(), PricePoint{d, p.msrpUsd, "msrp", "launch MSRP"});
    }
    std::sort(t.points.begin(), t.points.end(), [](const PricePoint& a, const PricePoint& b) { return a.date < b.date; });
    t.points.push_back(PricePoint{p.price.asOf, p.price.usd, "current", p.price.source});

    for (const auto& pt : t.points)
        if (pt.kind != "msrp" && (t.lowUsd <= 0 || pt.usd < t.lowUsd)) {
            t.lowUsd = pt.usd;
            t.lowDate = pt.date;
        }

    // the part's own trend: from the most recent earlier street price at least ~4 weeks old
    const auto nowDays = daysFromIso(p.price.asOf);
    for (auto it = t.points.rbegin() + 1; nowDays && it != t.points.rend(); ++it) {
        if (it->kind == "msrp") continue;
        const auto d = daysFromIso(it->date);
        if (!d || *nowDays - *d < 25) continue;
        const double months = static_cast<double>(*nowDays - *d) / 30.44;
        t.recentMonthlyPct = (std::pow(p.price.usd / it->usd, 1.0 / months) - 1.0) * 100.0;
        t.recentFromData = true;
        break;
    }

    const PriceMarket* m = market(db, c);
    t.marketMonthlyPct = m ? m->monthlyPct : 0.0;
    t.marketOutlook = m ? m->outlook : "stable";
    t.marketNote = m ? m->note : "";
    if (!t.recentFromData) t.recentMonthlyPct = t.marketMonthlyPct;

    // forecast
    for (int i = 1; i <= forecastMonths; ++i)
        t.forecast.push_back(PricePoint{addMonthsIso(p.price.asOf, i), projectedPrice(db, c, p, i), "forecast",
                                        "market drift"});
    const double later = t.forecast.empty() ? t.currentUsd : t.forecast.back().usd;

    // advice
    const double mkt = t.marketMonthlyPct, own = t.recentMonthlyPct;
    const std::string cat = inSentence(c);
    std::string Cat = cat;
    Cat[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(Cat[0])));
    if (mkt >= 2.0 && !(t.recentFromData && own <= -2.0)) {
        t.advice = PriceAdvice::BuyNow;
        t.headline = "Buy now: prices are rising";
        t.detail = std::format("{} prices are rising about {}% a month; in {} months this part would cost "
                               "about {} ({:+.0f}).",
                               Cat, pct(mkt), forecastMonths, money(later), later - t.currentUsd);
    } else if (mkt <= -2.0 || (t.recentFromData && own <= -2.0)) {
        t.advice = PriceAdvice::Wait;
        t.headline = "Wait if you can: prices are falling";
        t.detail = t.recentFromData && own <= -2.0
                       ? std::format("This part has fallen about {}% a month recently.", pct(own))
                       : std::format("{} prices are falling about {}% a month.", Cat, pct(mkt));
    } else if (t.recentFromData && own >= 2.0) {
        t.advice = PriceAdvice::BuyNow;
        t.headline = "Buy soon: this part is getting dearer";
        t.detail = std::format("Its price rose about {}% a month recently.", pct(own));
    } else {
        t.advice = PriceAdvice::Neutral;
        t.headline = "No rush: prices are stable";
        t.detail = std::format("No clear {} price trend; buy when you need it.", cat);
    }
    if (t.vsMsrp >= 1.3)
        t.detail += std::format(" It costs {:.1f}x its launch price", t.vsMsrp) +
                    (t.lowUsd > 0 && t.lowUsd < t.currentUsd * 0.9
                         ? std::format(" (it was {} in {}).", money(t.lowUsd), t.lowDate.substr(0, 7))
                         : ".");
    else if (t.vsMsrp > 0 && t.vsMsrp <= 0.9)
        t.detail += std::format(" It is {:.0f}% below its launch price.", (1.0 - t.vsMsrp) * 100.0);
    return t;
}

BuildPriceOutlook buildPriceOutlook(const Database& db, const Build& b, int months) {
    BuildPriceOutlook o;
    o.months = months;
    const ResolvedBuild rb = resolve(b, db);
    for (const auto& [c, p] : partsOf(rb)) {
        o.parts.push_back(priceTrend(db, c, *p, months));
        o.nowUsd += p->price.usd;
        o.laterUsd += projectedPrice(db, c, *p, months);
    }
    if (o.nowUsd <= 0) return o;
    const double d = o.laterUsd - o.nowUsd;
    // which categories drive the change
    std::map<std::string, double> by;
    for (const auto& [c, p] : partsOf(rb)) by[inSentence(c)] += projectedPrice(db, c, *p, months) - p->price.usd;
    std::vector<std::pair<std::string, double>> top(by.begin(), by.end());
    std::sort(top.begin(), top.end(), [](auto& x, auto& y) { return x.second > y.second; });
    std::string drivers;
    for (size_t i = 0; i < top.size() && i < 2; ++i)
        if (top[i].second >= 1) drivers += (drivers.empty() ? "" : " and ") + top[i].first;
    if (std::abs(d) < 1)
        o.summary = std::format("Prices for these parts are stable; waiting {} months changes nothing.", months);
    else
        o.summary = std::format("Waiting {} months would cost about {} {} ({:+.0f}%){}.", months, money(std::abs(d)),
                                d > 0 ? "more" : "less", d / o.nowUsd * 100.0,
                                drivers.empty() ? "" : ", mostly from the " + drivers);
    return o;
}

}  // namespace ssembl

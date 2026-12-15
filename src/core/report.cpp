#include "ssembl/report.hpp"

#include <algorithm>
#include <format>
#include <nlohmann/json.hpp>
#include <sstream>

namespace ssembl {

BuildReport makeReport(const Database& db, const Build& b, const Scenario& sc, bool withAdvice) {
    BuildReport r;
    r.build = b;
    r.check = RuleEngine(db).check(b);
    r.sim = Simulator(db).run(b, sc);
    if (withAdvice) r.advice = Advisor(db).advise(b, sc);
    return r;
}

std::string scenarioLabel(const Scenario& sc) {
    std::string s = std::format("{} {}", toString(sc.res), toString(sc.quality));
    if (sc.rayTracing) s += ", ray tracing";
    if (sc.upscaling != Upscaling::Off) s += std::format(", upscaling {}", toString(sc.upscaling));
    if (sc.frameGen > 1) s += std::format(", frame gen {}x", sc.frameGen);
    return s;
}

namespace {

std::string esc(const std::string& s) {
    std::string o;
    for (char c : s) {
        switch (c) {
        case '&': o += "&amp;"; break;
        case '<': o += "&lt;"; break;
        case '>': o += "&gt;"; break;
        case '"': o += "&quot;"; break;
        default: o += c;
        }
    }
    return o;
}

std::string csvField(const std::string& s) {
    if (s.find_first_of(",\"\n") == std::string::npos) return s;
    std::string o = "\"";
    for (char c : s) o += c == '"' ? std::string("\"\"") : std::string(1, c);
    return o + "\"";
}

std::string icon(Severity s) {
    switch (s) {
    case Severity::Error: return "[ERROR]";
    case Severity::Warning: return "[WARN]";
    case Severity::Info: return "[INFO]";
    }
    return "";
}

void mdBuild(std::ostringstream& o, const Database& db, const BuildReport& r, const Scenario& sc) {
    const SimResult& s = r.sim;
    o << "## " << r.build.name << "\n\n";
    o << std::format("**Total ${:.0f}** · {} · {} · Gaming {:.0f}/100 at {} · Overall {:.0f}/100\n\n",
                     s.cost.totalUsd, s.scores.tier, s.scores.targetResolution, s.scores.gamingScenario,
                     toString(sc.res), s.scores.overall);
    o << "| Part | Choice | Price | vs MSRP | Price date |\n|---|---|---:|---:|---|\n";
    for (const auto& l : s.cost.lines)
        o << std::format("| {} | {} | ${:.2f} | {} | {} |\n", toString(l.category), l.name, l.usd,
                         l.vsMsrp > 0 ? std::format("{:.2f}x", l.vsMsrp) : "-", l.asOf);
    if (r.build.budgetUsd > 0)
        o << std::format("\nBudget ${:.0f}: {}\n", r.build.budgetUsd,
                         s.cost.overBudgetUsd > 0 ? std::format("${:.0f} over", s.cost.overBudgetUsd)
                                                  : std::format("${:.0f} under", -s.cost.overBudgetUsd));
    o << "\n### Compatibility\n\n";
    if (r.check.issues.empty()) o << "No issues found.\n";
    for (const auto& i : r.check.issues)
        o << std::format("- {} **{}** {} — {}\n", icon(i.severity), i.ruleId, i.message, i.fix);
    if (!s.complete) {
        o << "\nIncomplete build (missing: ";
        for (size_t k = 0; k < s.missing.size(); ++k) o << (k ? ", " : "") << s.missing[k];
        o << "); results below are partial.\n";
    }
    o << "\n### Performance (" << scenarioLabel(sc) << ")\n\n";
    o << "| Game | Avg fps | Range | 1% low | Limited by | CPU fps | GPU fps |\n|---|---:|---|---:|---|---:|---:|\n";
    for (const auto& g : s.games) {
        std::string avg = g.displayedFps > g.fps + 0.5 ? std::format("{:.0f} ({:.0f} rendered)", g.displayedFps, g.fps)
                                                       : std::format("{:.0f}", g.fps);
        o << std::format("| {} | {} | {:.0f}-{:.0f} | {:.0f} | {} | {:.0f} | {:.0f} |\n", g.name, avg, g.fpsLo,
                         g.fpsHi, g.low1, g.limiter, g.cpuFps, g.gpuFps);
    }
    o << std::format("\nSuite average at 1080p / 1440p / 4K: {:.0f} / {:.0f} / {:.0f} fps.\n", s.suiteFpsByRes[0],
                     s.suiteFpsByRes[1], s.suiteFpsByRes[2]);
    o << "\n### Power, thermals, noise, storage\n\n";
    o << std::format("- Power: {:.0f} W gaming, {:.0f} W peak; PSU minimum {:.0f} W", s.power.gamingW, s.power.peakW,
                     s.power.psuMinW);
    if (s.power.psuW > 0)
        o << std::format(" (selected {:.0f} W, {:.0f}% peak load); about ${:.0f}/year in electricity", s.power.psuW,
                         s.power.peakLoad * 100, s.power.yearlyCostUsd);
    o << "\n";
    o << std::format("- CPU: {:.0f} degC full load, {:.0f} degC gaming with {}{}\n", s.thermal.cpuTempLoadC,
                     s.thermal.cpuTempGamingC, s.thermal.coolerName,
                     s.thermal.throttles ? std::format(" (throttles to {:.0f}% multithread)", s.thermal.mtPerfFactor * 100)
                                         : "");
    if (s.thermal.gpuTempC > 0) o << std::format("- GPU: about {:.0f} degC\n", s.thermal.gpuTempC);
    o << std::format("- Noise: {:.0f} dBA ({})\n", s.noise.dba, s.noise.label);
    o << std::format("- Storage: {} GB, {}; load times x{:.2f} vs PCIe 4.0\n", s.storage.totalGb, s.storage.bootClass,
                     s.storage.loadMultiplier);
    o << std::format("- Workstation: {:.0f} multithread points, render time x{:.2f} vs the reference CPU\n",
                     s.workstation.mtScore, s.workstation.renderTimeRel);
    o << "\n### Scores\n\n| Gaming 1080p | Gaming 1440p | Gaming 4K | Workstation | Value | Efficiency | Thermals & noise | Upgradeability |\n|---:|---:|---:|---:|---:|---:|---:|---:|\n";
    o << std::format("| {:.0f} | {:.0f} | {:.0f} | {:.0f} | {:.0f} | {:.0f} | {:.0f} | {:.0f} |\n", s.scores.gaming[0],
                     s.scores.gaming[1], s.scores.gaming[2], s.scores.workstation, s.scores.value,
                     s.scores.efficiency, s.scores.thermals, s.scores.upgradeability);
    if (!r.advice.verdict.empty()) {
        o << "\n### Advisor\n\n" << r.advice.verdict << "\n\n";
        for (const auto& b : r.advice.balance) o << "- **" << b.title << ".** " << b.detail << "\n";
        if (!r.advice.upgrades.empty()) o << "\nBest upgrades per dollar:\n\n";
        for (const auto& u : r.advice.upgrades) o << "1. " << u.title << ": " << u.detail << "\n";
        if (!r.advice.savings.empty()) o << "\nSavings:\n\n";
        for (const auto& u : r.advice.savings) o << "- " << u.title << " (" << u.detail << ")\n";
    }
    o << "\n";
    (void)db;
}

std::string svgBars(const std::vector<std::pair<std::string, std::vector<double>>>& rows,
                    const std::vector<std::string>& series, const std::string& unit) {
    static const char* colors[] = {"#2a78c2", "#e0832b", "#3f9e6b", "#b0458f"};
    double maxV = 1;
    for (const auto& r : rows)
        for (double v : r.second) maxV = std::max(maxV, v);
    const int barH = 14, gap = 3, labelW = 230, chartW = 420;
    const int groupH = static_cast<int>(series.size()) * (barH + gap) + 8;
    const int h = static_cast<int>(rows.size()) * groupH + 30;
    std::ostringstream o;
    o << std::format("<svg xmlns='http://www.w3.org/2000/svg' width='{}' height='{}' font-family='sans-serif' "
                     "font-size='12'>",
                     labelW + chartW + 70, h);
    int y = 0;
    for (const auto& r : rows) {
        o << std::format("<text x='0' y='{}'>{}</text>", y + barH, esc(r.first));
        for (size_t i = 0; i < r.second.size(); ++i) {
            const double w = chartW * r.second[i] / maxV;
            o << std::format("<rect x='{}' y='{}' width='{:.1f}' height='{}' fill='{}'><title>{}: {:.0f} {}</title></rect>",
                             labelW, y, w, barH, colors[i % 4], esc(series[i]), r.second[i], unit);
            o << std::format("<text x='{:.1f}' y='{}' font-size='11'>{:.0f}</text>", labelW + w + 4, y + barH - 2,
                             r.second[i]);
            y += barH + gap;
        }
        y += 8;
    }
    int lx = labelW;
    for (size_t i = 0; i < series.size(); ++i) {
        o << std::format("<rect x='{}' y='{}' width='10' height='10' fill='{}'/><text x='{}' y='{}'>{}</text>", lx,
                         y + 6, colors[i % 4], lx + 14, y + 15, esc(series[i]));
        lx += 14 + static_cast<int>(series[i].size()) * 7 + 16;
    }
    o << "</svg>";
    return o.str();
}

}  // namespace

std::string toMarkdown(const Database& db, const std::vector<BuildReport>& reports, const Scenario& sc) {
    std::ostringstream o;
    o << "# ssembl build report\n\n";
    o << "Prices as of " << db.pricesAsOf << " (USD). Scenario: " << scenarioLabel(sc)
      << ". FPS are model estimates with a confidence range; see docs/models.md.\n\n";
    if (reports.size() > 1) {
        o << "## Comparison\n\n| | ";
        for (const auto& r : reports) o << r.build.name << " | ";
        o << "\n|---|";
        for (size_t i = 0; i < reports.size(); ++i) o << "---:|";
        o << "\n";
        auto row = [&](const std::string& label, auto fn, bool higherBetter) {
            std::vector<double> v;
            for (const auto& r : reports) v.push_back(fn(r.sim));
            const double best = higherBetter ? *std::max_element(v.begin(), v.end()) : *std::min_element(v.begin(), v.end());
            o << "| " << label << " | ";
            for (double x : v) o << (x == best ? std::format("**{:.0f}**", x) : std::format("{:.0f}", x)) << " | ";
            o << "\n";
        };
        row("Total $", [](const SimResult& s) { return s.cost.totalUsd; }, false);
        row("Suite fps 1080p", [](const SimResult& s) { return s.suiteFpsByRes[0]; }, true);
        row("Suite fps 1440p", [](const SimResult& s) { return s.suiteFpsByRes[1]; }, true);
        row("Suite fps 4K", [](const SimResult& s) { return s.suiteFpsByRes[2]; }, true);
        row("$ per fps", [](const SimResult& s) { return s.cost.usdPerFps; }, false);
        row("Gaming W", [](const SimResult& s) { return s.power.gamingW; }, false);
        row("CPU load degC", [](const SimResult& s) { return s.thermal.cpuTempLoadC; }, false);
        row("Noise dBA", [](const SimResult& s) { return s.noise.dba; }, false);
        row("Overall score", [](const SimResult& s) { return s.scores.overall; }, true);
        o << "\n";
        for (size_t i = 1; i < reports.size(); ++i)
            o << "- " << diffSummary(db, reports[0].build, reports[0].sim, reports[i].build, reports[i].sim, sc) << "\n";
        o << "\n";
    }
    for (const auto& r : reports) mdBuild(o, db, r, sc);
    return o.str();
}

std::string toHtml(const Database& db, const std::vector<BuildReport>& reports, const Scenario& sc) {
    std::ostringstream o;
    o << "<!DOCTYPE html><html lang='en'><head><meta charset='utf-8'><title>ssembl build report</title><style>"
         "body{font-family:system-ui,sans-serif;max-width:1000px;margin:2em auto;padding:0 1em;color:#1d2330}"
         "table{border-collapse:collapse;margin:.5em 0 1.2em}td,th{border:1px solid #d5d9e0;padding:4px 8px;text-align:left}"
         "th{background:#f1f3f7}td.n{text-align:right}.error{color:#b3261e}.warning{color:#9a6400}.info{color:#1f5fa8}"
         ".card{display:inline-block;border:1px solid #d5d9e0;border-radius:6px;padding:6px 12px;margin:4px}"
         "small{color:#5b6475}</style></head><body>";
    o << "<h1>ssembl build report</h1><p><small>Prices as of " << esc(db.pricesAsOf) << " (USD). Scenario: "
      << esc(scenarioLabel(sc)) << ". FPS are model estimates with a confidence range.</small></p>";

    // FPS chart across builds
    std::vector<std::string> series;
    for (const auto& r : reports) series.push_back(r.build.name);
    std::vector<std::pair<std::string, std::vector<double>>> rows;
    if (!reports.empty())
        for (size_t gi = 0; gi < reports[0].sim.games.size(); ++gi) {
            std::vector<double> v;
            for (const auto& r : reports) v.push_back(gi < r.sim.games.size() ? r.sim.games[gi].fps : 0.0);
            rows.emplace_back(reports[0].sim.games[gi].name, v);
        }
    o << "<h2>Average fps, " << esc(scenarioLabel(sc)) << "</h2>" << svgBars(rows, series, "fps");
    if (reports.size() > 1) {
        o << "<h2>Comparison</h2><ul>";
        for (size_t i = 1; i < reports.size(); ++i)
            o << "<li>" << esc(diffSummary(db, reports[0].build, reports[0].sim, reports[i].build, reports[i].sim, sc))
              << "</li>";
        o << "</ul>";
    }
    for (const auto& r : reports) {
        const SimResult& s = r.sim;
        o << "<h2>" << esc(r.build.name) << "</h2>";
        o << std::format("<div class='card'>Total <b>${:.0f}</b></div><div class='card'>{}</div><div class='card'>{}</div>"
                         "<div class='card'>Overall <b>{:.0f}</b>/100</div>",
                         s.cost.totalUsd, esc(s.scores.tier), esc(s.scores.targetResolution), s.scores.overall);
        o << "<table><tr><th>Part</th><th>Choice</th><th>Price</th><th>vs MSRP</th><th>Date</th></tr>";
        for (const auto& l : s.cost.lines)
            o << std::format("<tr><td>{}</td><td>{}</td><td class=n>${:.2f}</td><td class=n>{}</td><td>{}</td></tr>",
                             toString(l.category), esc(l.name), l.usd,
                             l.vsMsrp > 0 ? std::format("{:.2f}x", l.vsMsrp) : "-", esc(l.asOf));
        o << "</table>";
        std::vector<std::pair<std::string, std::vector<double>>> cost;
        for (const auto& [cat, v] : s.cost.byCategory) cost.emplace_back(cat, std::vector<double>{v});
        std::sort(cost.begin(), cost.end(), [](auto& x, auto& y) { return x.second[0] > y.second[0]; });
        o << "<h3>Where the money went</h3>" << svgBars(cost, {"USD"}, "USD");
        o << "<h3>Compatibility</h3><ul>";
        if (r.check.issues.empty()) o << "<li>No issues found.</li>";
        for (const auto& i : r.check.issues)
            o << "<li class='" << toString(i.severity) << "'><b>" << esc(i.ruleId) << "</b> " << esc(i.message)
              << " <small>" << esc(i.fix) << "</small></li>";
        o << "</ul><h3>Performance</h3><table><tr><th>Game</th><th>Avg fps</th><th>Range</th><th>1% low</th><th>Limited by</th></tr>";
        for (const auto& g : s.games)
            o << std::format("<tr><td>{}</td><td class=n>{:.0f}</td><td>{:.0f}-{:.0f}</td><td class=n>{:.0f}</td><td>{}</td></tr>",
                             esc(g.name), g.displayedFps, g.fpsLo, g.fpsHi, g.low1, g.limiter);
        o << "</table>";
        o << std::format("<p>Power {:.0f} W gaming / {:.0f} W peak, PSU minimum {:.0f} W. CPU {:.0f} degC under load "
                         "({}). Noise {:.0f} dBA ({}). Storage {}.</p>",
                         s.power.gamingW, s.power.peakW, s.power.psuMinW, s.thermal.cpuTempLoadC,
                         esc(s.thermal.coolerName), s.noise.dba, s.noise.label, esc(s.storage.bootClass));
        if (!r.advice.verdict.empty()) {
            o << "<h3>Advisor</h3><p>" << esc(r.advice.verdict) << "</p><ul>";
            for (const auto& b : r.advice.balance) o << "<li><b>" << esc(b.title) << ".</b> " << esc(b.detail) << "</li>";
            for (const auto& u : r.advice.upgrades) o << "<li>Upgrade: " << esc(u.title) << " — " << esc(u.detail) << "</li>";
            for (const auto& u : r.advice.savings) o << "<li>Saving: " << esc(u.title) << "</li>";
            o << "</ul>";
        }
    }
    o << "<p><small>Generated by ssembl. Data sources: data/SOURCES.md.</small></p></body></html>\n";
    return o.str();
}

std::string partsCsv(const Database& db, const std::vector<Build>& builds) {
    std::ostringstream o;
    o << "build,category,part_id,name,price_usd,price_date,msrp_usd,data_quality\n";
    for (const auto& b : builds) {
        const ResolvedBuild rb = resolve(b, db);
        for (auto [cat, p] : partsOf(rb))
            o << csvField(b.name) << ',' << toString(cat) << ',' << p->id << ',' << csvField(p->displayName()) << ','
              << std::format("{:.2f}", p->price.usd) << ',' << p->price.asOf << ','
              << (p->msrpUsd > 0 ? std::format("{:.2f}", p->msrpUsd) : "") << ',' << toString(p->dq) << '\n';
    }
    return o.str();
}

std::string shortSummary(const BuildReport& r, const Scenario& sc) {
    const SimResult& s = r.sim;
    std::string parts;
    for (const auto& l : s.cost.lines) {
        if (l.category == Category::Cpu || l.category == Category::Gpu)
            parts += (parts.empty() ? "" : " + ") + l.name;
    }
    return std::format("{}: {} — ${:.0f} — ~{:.0f} fps avg at {} ({}) — {} — {} issue(s)", r.build.name, parts,
                       s.cost.totalUsd, s.suite.fps, toString(sc.res), s.scores.tier, s.scores.targetResolution,
                       r.check.count(Severity::Error) + r.check.count(Severity::Warning));
}

std::string toJsonReport(const Database& db, const std::vector<BuildReport>& reports, const Scenario& sc, int indent) {
    using nlohmann::json;
    json doc{{"prices_as_of", db.pricesAsOf}, {"scenario", scenarioLabel(sc)}, {"builds", json::array()}};
    for (const auto& r : reports) {
        const SimResult& s = r.sim;
        json b{{"name", r.build.name}, {"valid", r.check.valid()}, {"complete", s.complete}, {"missing", s.missing}};
        json issues = json::array();
        for (const auto& i : r.check.issues)
            issues.push_back({{"rule", i.ruleId}, {"severity", toString(i.severity)}, {"message", i.message},
                              {"fix", i.fix}, {"parts", i.parts}, {"suggestions", i.suggestions}});
        b["issues"] = issues;
        json parts = json::array();
        for (const auto& l : s.cost.lines)
            parts.push_back({{"category", toString(l.category)}, {"id", l.id}, {"name", l.name}, {"usd", l.usd},
                             {"price_date", l.asOf}, {"msrp_usd", l.msrp}});
        b["parts"] = parts;
        b["cost"] = {{"total_usd", s.cost.totalUsd}, {"usd_per_fps", s.cost.usdPerFps},
                     {"over_budget_usd", s.cost.overBudgetUsd}, {"by_category", s.cost.byCategory}};
        json games = json::array();
        for (const auto& g : s.games)
            games.push_back({{"id", g.gameId}, {"name", g.name}, {"fps", g.fps}, {"fps_low", g.fpsLo}, {"fps_high", g.fpsHi},
                             {"low_1pct", g.low1}, {"displayed_fps", g.displayedFps}, {"cpu_fps", g.cpuFps},
                             {"gpu_fps", g.gpuFps}, {"limiter", g.limiter}, {"gpu_utilization", g.gpuUtilization},
                             {"vram_short", g.vramShort}, {"confidence", toString(g.confidence)}, {"trace", g.trace}});
        b["games"] = games;
        b["suite_fps_by_resolution"] = {{"1080p", s.suiteFpsByRes[0]}, {"1440p", s.suiteFpsByRes[1]}, {"4k", s.suiteFpsByRes[2]}};
        b["power"] = {{"gaming_w", s.power.gamingW}, {"peak_w", s.power.peakW}, {"psu_min_w", s.power.psuMinW},
                      {"psu_w", s.power.psuW}, {"peak_load", s.power.peakLoad}, {"yearly_kwh", s.power.yearlyKwh},
                      {"yearly_cost_usd", s.power.yearlyCostUsd}, {"trace", s.power.trace}};
        b["thermal"] = {{"cooler", s.thermal.coolerName}, {"cpu_load_c", s.thermal.cpuTempLoadC},
                        {"cpu_gaming_c", s.thermal.cpuTempGamingC}, {"throttles", s.thermal.throttles},
                        {"mt_perf_factor", s.thermal.mtPerfFactor}, {"gpu_c", s.thermal.gpuTempC}, {"trace", s.thermal.trace}};
        b["noise"] = {{"dba", s.noise.dba}, {"label", s.noise.label}};
        b["storage"] = {{"total_gb", s.storage.totalGb}, {"load_multiplier", s.storage.loadMultiplier},
                        {"boot", s.storage.bootClass}, {"library_fits", s.storage.libraryFits}};
        b["workstation"] = {{"mt_score", s.workstation.mtScore}, {"st_score", s.workstation.stScore},
                            {"render_time_rel", s.workstation.renderTimeRel}};
        b["scores"] = {{"gaming_1080p", s.scores.gaming[0]}, {"gaming_1440p", s.scores.gaming[1]},
                       {"gaming_4k", s.scores.gaming[2]}, {"gaming", s.scores.gamingScenario},
                       {"workstation", s.scores.workstation}, {"value", s.scores.value},
                       {"efficiency", s.scores.efficiency}, {"thermals", s.scores.thermals},
                       {"upgradeability", s.scores.upgradeability}, {"overall", s.scores.overall},
                       {"tier", s.scores.tier}, {"target_resolution", s.scores.targetResolution}};
        auto sug = [](const std::vector<Suggestion>& v) {
            json a = json::array();
            for (const auto& x : v)
                a.push_back({{"kind", x.kind}, {"title", x.title}, {"detail", x.detail}, {"slot", toString(x.slot)},
                             {"part", x.partId}, {"delta_score", x.deltaScore}, {"delta_fps_pct", x.deltaFpsPct},
                             {"delta_usd", x.deltaUsd}, {"score_per_100usd", x.scorePer100}});
            return a;
        };
        b["advice"] = {{"verdict", r.advice.verdict}, {"balance", sug(r.advice.balance)},
                       {"upgrades", sug(r.advice.upgrades)}, {"savings", sug(r.advice.savings)}};
        doc["builds"].push_back(b);
    }
    return doc.dump(indent) + "\n";
}

}  // namespace ssembl

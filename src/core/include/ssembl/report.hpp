// ssembl core: Markdown, HTML and CSV export (PRD FR-RPT-1, FR-RPT-2).
#pragma once

#include <string>
#include <vector>

#include "ssembl/advisor.hpp"

namespace ssembl {

/// One build with everything computed for it, ready to report.
struct BuildReport {
    Build build;
    CheckResult check;
    SimResult sim;
    Advice advice;
};

BuildReport makeReport(const Database& db, const Build& b, const Scenario& sc, bool withAdvice = true);

std::string scenarioLabel(const Scenario& sc);

/// Markdown report of one or more builds (a comparison table when there are several).
std::string toMarkdown(const Database& db, const std::vector<BuildReport>& reports, const Scenario& sc);
/// Self-contained HTML report with inline SVG charts.
std::string toHtml(const Database& db, const std::vector<BuildReport>& reports, const Scenario& sc);
/// Parts list as CSV (build, category, part id, name, price, price date, MSRP, data quality).
std::string partsCsv(const Database& db, const std::vector<Build>& builds);
/// Machine-readable report (same content as Markdown), for scripting (FR-CLI-1).
std::string toJsonReport(const Database& db, const std::vector<BuildReport>& reports, const Scenario& sc, int indent = 2);
/// Short shareable text summary (FR-RPT-2).
std::string shortSummary(const BuildReport& r, const Scenario& sc);

}  // namespace ssembl

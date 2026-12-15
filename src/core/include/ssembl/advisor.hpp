// ssembl core: advisor (balance checks, upgrade search), onboarding wizard and build diffs.
#pragma once

#include <string>
#include <vector>

#include "ssembl/compat.hpp"

namespace ssembl {

struct Suggestion {
    std::string kind;  ///< "balance", "upgrade" or "saving"
    std::string title;
    std::string detail;
    Category slot = Category::Cpu;
    std::string partId;       ///< part to swap in ("" for advice without a concrete part)
    double deltaScore = 0;    ///< change in the target score (0-100 scale)
    double deltaFpsPct = 0;   ///< change in suite fps at the scenario, percent
    double deltaUsd = 0;      ///< extra cost (negative = saving)
    double scorePer100 = 0;   ///< deltaScore per extra $100
};

struct Advice {
    std::vector<Suggestion> balance;   ///< FR-ADV-2
    std::vector<Suggestion> upgrades;  ///< FR-ADV-3, ranked by score per dollar
    std::vector<Suggestion> savings;   ///< cheaper parts with no meaningful loss
    std::string verdict;
};

class Advisor {
public:
    explicit Advisor(const Database& db) : db_(db), sim_(db), rules_(db) {}

    Advice advise(const Build& b, const Scenario& sc, size_t topN = 3) const;

    /// Rank catalog alternatives for one slot by target-score gain per extra dollar.
    std::vector<Suggestion> searchSlot(const Build& b, const Scenario& sc, Category slot) const;

    /// The score the advisor optimises for this workload.
    static double targetScore(const SimResult& r, Workload w);

    /// Apply a suggestion to a build.
    static Build apply(const Build& b, const Suggestion& s) { return RuleEngine::withPart(b, s.slot, s.partId); }

private:
    const Database& db_;
    Simulator sim_;
    RuleEngine rules_;
};

/// Onboarding wizard input (FR-ADV-4).
struct WizardInput {
    double budgetUsd = 2000;
    Workload use = Workload::Gaming;
    Resolution res = Resolution::R1440p;
    bool smallFormFactor = false;
    bool quiet = false;
};

struct WizardResult {
    bool found = false;
    Build build;
    std::vector<std::string> explanation;
};

/// Search the catalog for the best complete, valid build under the budget.
/// This doubles as a simple budget optimizer (US15).
WizardResult runWizard(const Database& db, const WizardInput& in);

/// One-line comparison, e.g. "B costs $340 more and is 22% faster at 1440p, mainly from the GPU." (FR-CMPR-3)
std::string diffSummary(const Database& db, const Build& a, const SimResult& ra, const Build& b, const SimResult& rb,
                        const Scenario& sc);

}  // namespace ssembl

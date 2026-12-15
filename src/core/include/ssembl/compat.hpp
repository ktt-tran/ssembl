// ssembl core: compatibility rule engine (PRD FR-CMP, rules CMP-01..22).
#pragma once

#include <string>
#include <vector>

#include "ssembl/sim.hpp"

namespace ssembl {

enum class Severity { Error, Warning, Info };
std::string_view toString(Severity s);

/// One finding. Errors block a "valid" build; warnings work but are risky; info are tips.
struct Issue {
    std::string ruleId;    ///< CMP-xx, or MISSING for empty slots
    Severity severity = Severity::Info;
    std::string message;   ///< what is wrong, in plain language
    std::string fix;       ///< what to do about it
    std::vector<std::string> parts;        ///< affected part ids
    std::vector<std::string> suggestions;  ///< catalog part ids that would fix it
};

struct CheckResult {
    std::vector<Issue> issues;
    bool valid() const { return count(Severity::Error) == 0; }
    int count(Severity s) const;
    bool has(const std::string& ruleId) const;
    bool has(const std::string& ruleId, Severity s) const;
};

/// Static description of every rule, for docs and the UI.
struct RuleInfo {
    std::string id, title, severity;
};
const std::vector<RuleInfo>& ruleCatalog();

class RuleEngine {
public:
    explicit RuleEngine(const Database& db) : db_(db), sim_(db) {}

    /// Check a build. `requireComplete` adds MISSING errors for empty required slots.
    CheckResult check(const Build& b, bool requireComplete = true) const;

    /// Would adding `partId` of category `c` to the build introduce new errors?
    /// Used to grey out incompatible parts in the catalog (US2).
    std::vector<Issue> conflictsIfAdded(const Build& b, Category c, const std::string& partId) const;

    /// Replace (or add, for memory/storage the first entry) a part in a build.
    static Build withPart(const Build& b, Category c, const std::string& partId);

private:
    const Database& db_;
    Simulator sim_;
};

}  // namespace ssembl

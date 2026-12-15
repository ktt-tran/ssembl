#include "ssembl/advisor.hpp"
#include "ssembl/optimizer.hpp"

#include <algorithm>
#include <cmath>
#include <format>

namespace ssembl {

namespace {
std::string usd(double v) { return std::format("${:.0f}", v); }

Scenario quick(const Scenario& sc) {
    Scenario s = sc;
    s.games = {"suite"};  // only the suite average, for fast searches
    return s;
}

const PartBase* current(const ResolvedBuild& rb, Category c) {
    switch (c) {
    case Category::Cpu: return rb.cpu;
    case Category::Gpu: return rb.gpu;
    case Category::Motherboard: return rb.board;
    case Category::Memory: return rb.memory.empty() ? nullptr : rb.memory.front();
    case Category::Storage: return rb.storage.empty() ? nullptr : rb.storage.front();
    case Category::Psu: return rb.psu;
    case Category::Case: return rb.pcCase;
    case Category::Cooler: return rb.cooler;
    }
    return nullptr;
}
}  // namespace

double Advisor::targetScore(const SimResult& r, Workload w) {
    switch (w) {
    case Workload::Gaming: return r.scores.gamingScenario;
    case Workload::Rendering: return r.scores.workstation;
    case Workload::Mixed: return 0.5 * r.scores.gamingScenario + 0.5 * r.scores.workstation;
    }
    return r.scores.gamingScenario;
}

std::vector<Suggestion> Advisor::searchSlot(const Build& b, const Scenario& sc, Category slot) const {
    std::vector<Suggestion> out;
    const Scenario q = quick(sc);
    const SimResult base = sim_.run(b, q);
    const double baseScore = targetScore(base, sc.workload);
    const ResolvedBuild rb = resolve(b, db_);
    const PartBase* cur = current(rb, slot);
    const double curPrice = cur ? cur->price.usd : 0.0;
    const int baseErrors = rules_.check(b, false).count(Severity::Error);

    const std::string curName = cur ? cur->displayName() : (slot == Category::Cooler && rb.boxCooler ? rb.boxCooler->name + " (bundled)" : "(none)");
    db_.forEach(slot, [&](const PartBase& p) {
        if (cur && p.id == cur->id) return;
        if (slot == Category::Storage && cur) {
            // never trade the OS drive down to a slower class or a smaller size
            const auto& d = static_cast<const Storage&>(p);
            const auto& c = static_cast<const Storage&>(*cur);
            auto rank = [](const std::string& i) { return i == "hdd" ? 0 : i == "sata" ? 1 : i == "pcie3" ? 2 : 3; };
            if (rank(d.interface) < rank(c.interface) || d.capacityGb < c.capacityGb) return;
        }
        const Build nb = RuleEngine::withPart(b, slot, p.id);
        if (rules_.check(nb, false).count(Severity::Error) > baseErrors) return;
        const SimResult r = sim_.run(nb, q);
        const double ds = targetScore(r, sc.workload) - baseScore;
        const double du = p.price.usd - curPrice;
        Suggestion s;
        s.slot = slot;
        s.partId = p.id;
        s.deltaScore = ds;
        s.deltaUsd = du;
        s.deltaFpsPct = base.suite.fps > 0 ? (r.suite.fps / base.suite.fps - 1.0) * 100.0 : 0.0;
        const std::string metric = sc.workload == Workload::Rendering
                                       ? std::format("{:+.0f}% multithread", (r.workstation.mtScore /
                                                                               std::max(1.0, base.workstation.mtScore) - 1) * 100)
                                       : std::format("{:+.0f}% fps at {}", s.deltaFpsPct, toString(sc.res));
        if (du > 0 && ds > 0.5) {
            s.kind = "upgrade";
            s.scorePer100 = ds / (du / 100.0);
            s.title = std::format("{} {} -> {}", toString(slot), curName, p.displayName());
            s.detail = std::format("{} for {} more ({:+.1f} score, {:.2f} points per $100)", metric, usd(du), ds,
                                   s.scorePer100);
            out.push_back(s);
        } else if (du < -15 && ds > -0.5) {
            s.kind = "saving";
            s.title = std::format("Save {} on the {}: {}", usd(-du), toString(slot), p.displayName());
            s.detail = std::format("{} ({:+.1f} score)", metric, ds);
            out.push_back(s);
        }
    });
    std::sort(out.begin(), out.end(), [](const Suggestion& x, const Suggestion& y) {
        if (x.kind != y.kind) return x.kind < y.kind;
        if (x.kind == "upgrade") return x.scorePer100 > y.scorePer100;
        return x.deltaUsd < y.deltaUsd;  // biggest saving first
    });
    return out;
}

Advice Advisor::advise(const Build& b, const Scenario& sc, size_t topN) const {
    Advice a;
    const ResolvedBuild rb = resolve(b, db_);
    const SimResult r = sim_.run(b, sc);
    auto bal = [&](std::string title, std::string detail, Category slot = Category::Cpu, std::string part = "") {
        Suggestion s;
        s.kind = "balance";
        s.title = std::move(title);
        s.detail = std::move(detail);
        s.slot = slot;
        s.partId = std::move(part);
        a.balance.push_back(std::move(s));
    };

    // ranked upgrades and savings across slots: the best value per slot, plus the
    // single biggest gain, so the list is not three variations of one swap
    std::vector<Suggestion> ups, saves;
    Suggestion biggest;
    for (Category c : {Category::Cpu, Category::Gpu, Category::Memory, Category::Cooler, Category::Storage}) {
        if (!current(rb, c) && c != Category::Gpu && c != Category::Cooler) continue;
        auto v = searchSlot(b, sc, c);
        bool upTaken = false, saveTaken = false;
        for (auto& s : v) {
            if (s.kind == "upgrade" && !upTaken) {
                ups.push_back(s);
                upTaken = true;
            }
            if (s.kind == "upgrade" && s.deltaScore > biggest.deltaScore) biggest = s;
            if (s.kind == "saving" && !saveTaken) {
                saves.push_back(s);
                saveTaken = true;
            }
        }
    }
    std::sort(ups.begin(), ups.end(), [](auto& x, auto& y) { return x.scorePer100 > y.scorePer100; });
    if (ups.size() > topN) ups.resize(topN);
    if (biggest.deltaScore > 0 &&
        std::none_of(ups.begin(), ups.end(), [&](auto& u) { return u.partId == biggest.partId; })) {
        biggest.title = "Biggest gain: " + biggest.title;
        ups.push_back(biggest);
    }
    std::sort(saves.begin(), saves.end(), [](auto& x, auto& y) { return x.deltaUsd < y.deltaUsd; });
    if (saves.size() > topN) saves.resize(topN);
    a.upgrades = ups;
    a.savings = saves;

    if (!rb.cpu) {
        a.verdict = "Add a CPU to start simulating.";
        return a;
    }
    const std::string res(toString(sc.res));

    // CPU- or GPU-bound
    int cpuBound = 0, n = 0;
    for (const auto& g : r.games) {
        if (g.gameId == "suite") continue;
        ++n;
        if (g.limiter == "CPU") ++cpuBound;
    }
    if (n > 0 && cpuBound * 2 >= n && sc.workload != Workload::Rendering) {
        std::string extra;
        for (const auto& u : ups)
            if (u.slot == Category::Cpu) {
                extra = std::format(" {} would add {:.0f}% for {} more.", db_.cpu(u.partId)->model, u.deltaFpsPct,
                                    usd(u.deltaUsd));
                break;
            }
        bal(std::format("CPU-limited in {} of {} games at {}", cpuBound, n, res),
            "The GPU waits for the CPU in these titles; a faster gaming CPU (X3D) raises fps." + extra, Category::Cpu);
    } else if (r.suite.limiter == "GPU" && r.suite.headroomPct > 120 && rb.gpu && rb.cpu->price.usd > 350 &&
               sc.workload == Workload::Gaming) {
        bal(std::format("The CPU has {:.0f}% headroom at {}", r.suite.headroomPct, res),
            "The GPU sets the frame rate; a cheaper CPU would give nearly the same fps and the savings could go to the GPU.",
            Category::Cpu);
    }

    // GPU share of the budget
    if (rb.gpu && r.cost.totalUsd > 0 && sc.workload == Workload::Gaming) {
        const double share = rb.gpu->price.usd / r.cost.totalUsd;
        if (share < 0.25)
            bal(std::format("Only {:.0f}% of the cost is the GPU", share * 100),
                "For gaming the GPU usually deserves 35-55% of the budget, even at Dec 2026 prices.", Category::Gpu);
        else if (share > 0.70)
            bal(std::format("{:.0f}% of the cost is the GPU", share * 100),
                "Check the CPU, memory and PSU are not being starved to afford it.", Category::Gpu);
    }
    if (!rb.gpu && sc.workload != Workload::Rendering)
        bal("No graphics card", "Integrated graphics suit light esports at 1080p low; any modern game needs a GPU.",
            Category::Gpu);

    // VRAM
    if (rb.gpu && rb.gpu->vramGb <= 8 && sc.res != Resolution::R1080p)
        bal(std::format("{} GB of VRAM at {}", rb.gpu->vramGb, res),
            "8 GB cards run out of memory in new games above 1080p (stutter, texture pop-in); 12-16 GB is safer.",
            Category::Gpu);
    for (const auto& g : r.games)
        if (g.vramShort && g.gameId != "suite") {
            bal("VRAM runs out in " + g.name, "Lower texture quality or choose a card with more VRAM.", Category::Gpu);
            break;
        }

    // memory size
    if (r.memory.totalGb > 0 && r.memory.totalGb < 32 && sc.workload != Workload::Rendering)
        bal(std::format("{} GB of RAM", r.memory.totalGb),
            "32 GB is the 2026 gaming baseline; 16 GB still works but 1% lows suffer in heavy games.", Category::Memory);
    if (r.memory.totalGb > 64 && sc.workload == Workload::Gaming)
        bal(std::format("{} GB of RAM for gaming", r.memory.totalGb),
            "Games do not use more than 32 GB; with DDR5 prices up 4-6x, the extra is better spent elsewhere.",
            Category::Memory);

    // overpaying for platform features
    if (rb.board) {
        const Chipset* ch = db_.chipset(rb.board->chipset);
        if (ch && ch->cpuOc && rb.board->price.usd > 350 && sc.workload == Workload::Gaming)
            bal(std::format("{} costs {}", rb.board->model, usd(rb.board->price.usd)),
                "High-end boards add overclocking and connectivity, not fps; a $200-250 board performs the same.",
                Category::Motherboard);
    }
    for (auto* d : rb.storage)
        if (d->interface == "pcie5" && sc.workload == Workload::Gaming) {
            bal("PCIe 5.0 SSD for gaming", "Games load about 4% faster than on a Gen4 drive; a Gen4 drive is the better value.",
                Category::Storage);
            break;
        }

    // PSU
    if (rb.psu && r.power.psuMinW > 0) {
        if (rb.psu->wattageW < r.power.psuMinW)
            bal(std::format("PSU below the {:.0f} W minimum", r.power.psuMinW),
                "Choose a larger PSU; see the compatibility issues.", Category::Psu);
        else if (rb.psu->wattageW > 2.0 * r.power.psuMinW && rb.psu->wattageW >= 1000)
            bal(std::format("{} W PSU for a {:.0f} W requirement", rb.psu->wattageW, r.power.psuMinW),
                "An oversized PSU runs at low, less efficient load; a smaller unit saves money.", Category::Psu);
    }

    // cooler
    if (r.thermal.throttles)
        bal(std::format("{} throttles {} under all-core load", r.thermal.coolerName, rb.cpu->model),
            std::format("It keeps about {:.0f}% of multithread performance. Gaming is mostly unaffected.",
                        r.thermal.mtPerfFactor * 100),
            Category::Cooler);
    else if (rb.cooler && rb.cooler->isAio() && rb.cpu->maxPowerW <= 100)
        bal("AIO cooler on a low-power CPU",
            std::format("{} draws at most {:.0f} W; a $35 tower cooler holds it just as well.", rb.cpu->model,
                        rb.cpu->maxPowerW),
            Category::Cooler);

    // noise
    if (r.noise.label == "Loud")
        bal(std::format("Loud under load ({:.0f} dBA)", r.noise.dba),
            "A larger cooler, fewer fans at lower speed or a lower-power GPU would quiet it.", Category::Cooler);

    // budget
    if (b.budgetUsd > 0) {
        if (r.cost.overBudgetUsd > 0)
            bal(std::format("{} over budget", usd(r.cost.overBudgetUsd)),
                a.savings.empty() ? "Look for cheaper parts in the largest cost categories."
                                  : "Start with: " + a.savings.front().title + ".");
        else if (-r.cost.overBudgetUsd > 0.15 * b.budgetUsd && !a.upgrades.empty())
            bal(std::format("{} under budget", usd(-r.cost.overBudgetUsd)),
                "Best use of it: " + a.upgrades.front().title + ".");
    }

    if (a.balance.empty())
        a.verdict = std::format("Well balanced for {} at {}. {}", toString(sc.workload), res, r.scores.targetResolution) + ".";
    else
        a.verdict = std::format("{} point{} to review. {}.", a.balance.size(), a.balance.size() == 1 ? "" : "s",
                                r.scores.targetResolution);
    return a;
}

// --------------------------------------------------------------- wizard ---

WizardResult runWizard(const Database& db, const WizardInput& in) {
    OptimizeInput o;
    o.budgetUsd = in.budgetUsd;
    o.scenario.res = in.res;
    o.scenario.workload = in.use;
    o.smallFormFactor = in.smallFormFactor;
    o.preferQuiet = in.quiet;
    o.runnersUp = 0;
    const OptimizeResult r = optimize(db, o);
    WizardResult w;
    w.found = r.found;
    w.explanation = r.explanation;
    if (!r.found) return w;
    w.build = r.best.build;
    w.build.name = std::format("Wizard: {} {} ${:.0f}", toString(in.use), toString(in.res), in.budgetUsd);
    if (in.smallFormFactor)
        if (const Case* c = db.pcCase(w.build.pcCase)) w.explanation.push_back("Small form factor: Mini-ITX board in " + c->model + ".");
    return w;
}

// ----------------------------------------------------------------- diff ---

std::string diffSummary(const Database& db, const Build& a, const SimResult& ra, const Build& b, const SimResult& rb,
                        const Scenario& sc) {
    const double dCost = rb.cost.totalUsd - ra.cost.totalUsd;
    const double dFps = ra.suite.fps > 0 ? (rb.suite.fps / ra.suite.fps - 1.0) * 100.0 : 0.0;
    // which slot explains most of the fps change: compare the limiting side
    std::string why;
    const ResolvedBuild xa = resolve(a, db), xb = resolve(b, db);
    const bool gpuChanged = (xa.gpu ? xa.gpu->id : "") != (xb.gpu ? xb.gpu->id : "");
    const bool cpuChanged = (xa.cpu ? xa.cpu->id : "") != (xb.cpu ? xb.cpu->id : "");
    if (gpuChanged && (!cpuChanged || rb.suite.limiter == "GPU" || ra.suite.limiter == "GPU")) why = ", mainly from the GPU";
    else if (cpuChanged) why = ", mainly from the CPU";
    std::string cost = std::abs(dCost) < 1 ? "costs the same"
                                           : std::format("costs ${:.0f} {}", std::abs(dCost), dCost > 0 ? "more" : "less");
    std::string perf = std::abs(dFps) < 1 ? "performs the same"
                                          : std::format("is {:.0f}% {}", std::abs(dFps), dFps > 0 ? "faster" : "slower");
    return std::format("{} {} and {} at {} than {}{}.", b.name, cost, perf, toString(sc.res), a.name,
                       std::abs(dFps) < 1 ? "" : why);
}

}  // namespace ssembl

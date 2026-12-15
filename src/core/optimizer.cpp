#include "ssembl/optimizer.hpp"

#include <algorithm>
#include <cmath>
#include <format>
#include <optional>
#include <set>

#include "ssembl/advisor.hpp"
#include "ssembl/compat.hpp"

namespace ssembl {

double optimizeObjective(const SimResult& r, const OptimizeInput& in) {
    const Workload w = in.scenario.workload;
    // creators still want a capable GPU: blend a little gaming score into rendering
    double s = w == Workload::Rendering ? 0.75 * r.scores.workstation + 0.25 * r.scores.gamingScenario
                                        : Advisor::targetScore(r, w);
    if (in.preferQuiet) s -= std::max(0.0, r.noise.dba - 36.0) * 1.5;
    // a CPU that runs near its limit under full load is within spec but leaves no margin for a warm room
    s -= std::max(0.0, r.thermal.cpuTempLoadC - 85.0) * 0.25;
    // among near-equal builds prefer the cheaper one
    if (in.budgetUsd > 0) s -= r.cost.totalUsd / in.budgetUsd * 0.5;
    return s;
}

namespace {

std::string lower(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return s;
}

std::string money(double v) {
    const long n = std::lround(v);
    std::string d = std::to_string(std::abs(n));
    for (int i = static_cast<int>(d.size()) - 3; i > 0; i -= 3) d.insert(static_cast<size_t>(i), ",");
    return (n < 0 ? "-$" : "$") + d;
}

class Optimizer {
public:
    Optimizer(const Database& db, const OptimizeInput& in) : db_(db), in_(in), sim_(db), rules_(db) {
        quick_ = in.scenario;
        if (quick_.games.empty()) quick_.games = {"suite"};
        quick_.priceMonthsAhead = 0;  // the budget is in today's prices
        memGb_ = in.minMemoryGb > 0 ? in.minMemoryGb
                 : in.scenario.workload == Workload::Rendering && in.budgetUsd >= 4000 ? 64
                 : in.budgetUsd < 1300                                                 ? 16
                                                                                       : 32;
        driveGb_ = in.minStorageGb > 0 ? in.minStorageGb : (in.budgetUsd < 1300 ? 1000 : 2000);
        // a required kit or drive sets the size unless a minimum was given
        if (auto it = in.require.find(Category::Memory); it != in.require.end() && in.minMemoryGb == 0)
            if (const MemoryKit* m = db.memoryKit(it->second)) memGb_ = m->capacityGb;
        if (auto it = in.require.find(Category::Storage); it != in.require.end() && in.minStorageGb == 0)
            if (const Storage* d = db.drive(it->second)) driveGb_ = d->capacityGb;
        buildPools();
    }

    OptimizeResult run();

private:
    struct Eval {
        bool ok = false;
        double objective = -1e9;
        SimResult r;
    };

    bool allowed(Category c, const PartBase& p) const {
        if (std::find(in_.exclude.begin(), in_.exclude.end(), p.id) != in_.exclude.end()) return false;
        if (p.dq == DQ::Unverified) return false;
        auto it = in_.require.find(c);
        return it == in_.require.end() || it->second.empty() || it->second == p.id;
    }
    static bool brandOk(const std::string& want, const std::string& brand) {
        return want.empty() || lower(want) == lower(brand);
    }

    void buildPools();
    const Motherboard* pickBoard(const Cpu& cpu, const Case& pc, const MemoryKit& mem) const;
    const MemoryKit* pickMemory(const Motherboard& board) const;
    /// Cheapest adequate cooler id; "" = the CPU's box cooler is enough; nullopt = nothing works.
    std::optional<std::string> pickCooler(const Build& b) const;
    const Psu* pickPsu(const Build& b) const;
    /// Re-pick board, memory, cooler and PSU when the current ones no longer work after a swap.
    bool repair(Build& b) const;
    double price(const Build& b) const;
    Eval evaluate(const Build& b);
    void localSearch(Build& b, Eval& e, bool lockCpuGpu);

    const Database& db_;
    const OptimizeInput& in_;
    Simulator sim_;
    RuleEngine rules_;
    Scenario quick_;
    int memGb_ = 32, driveGb_ = 2000;
    int evaluated_ = 0;

    std::vector<const Cpu*> cpus_;
    std::vector<const Gpu*> gpus_;  // nullptr = no discrete GPU
    std::vector<const Motherboard*> boards_;
    std::vector<const MemoryKit*> mems_;
    std::vector<const Storage*> drives_;
    std::vector<const Psu*> psus_;
    std::vector<const Case*> cases_, seedCases_;
    std::vector<const Cooler*> coolers_;
};

template <class T>
std::vector<const T*> pool(const std::vector<T>& v, auto pred) {
    std::vector<const T*> out;
    for (const auto& x : v)
        if (pred(x)) out.push_back(&x);
    std::sort(out.begin(), out.end(), [](const T* a, const T* b) { return a->price.usd < b->price.usd; });
    return out;
}

void Optimizer::buildPools() {
    cpus_ = pool(db_.cpus, [&](const Cpu& c) {
        return allowed(Category::Cpu, c) && brandOk(in_.cpuBrand, c.brand) && (in_.requireGpu || c.igpu);
    });
    gpus_ = pool(db_.gpus, [&](const Gpu& g) {
        return allowed(Category::Gpu, g) && !g.legacy && brandOk(in_.gpuBrand, g.brand);
    });
    if (!in_.requireGpu && (!in_.require.contains(Category::Gpu) || in_.require.at(Category::Gpu).empty()))
        gpus_.insert(gpus_.begin(), nullptr);
    boards_ = pool(db_.motherboards, [&](const Motherboard& m) {
        return allowed(Category::Motherboard, m) && !m.backConnect && (!in_.smallFormFactor || m.formFactor == "ITX");
    });
    mems_ = pool(db_.memory, [&](const MemoryKit& m) { return allowed(Category::Memory, m) && m.capacityGb >= memGb_; });
    drives_ = pool(db_.storage, [&](const Storage& s) {
        return allowed(Category::Storage, s) && s.isM2() && s.capacityGb >= driveGb_;
    });
    psus_ = pool(db_.psus, [&](const Psu& p) { return allowed(Category::Psu, p) && p.atxVersion >= 3.0; });
    cases_ = pool(db_.cases, [&](const Case& c) {
        return allowed(Category::Case, c) && !c.backConnect &&
               (!in_.smallFormFactor || c.mbSupport == std::vector<std::string>{"ITX"});
    });
    coolers_ = pool(db_.coolers, [&](const Cooler& c) { return allowed(Category::Cooler, c) && c.type != "passive"; });

    // Seeding uses a few cheap, well-ventilated cases; local search may still pick any case.
    for (const Case* c : cases_)
        if (seedCases_.size() < 3 && (in_.smallFormFactor || c->airflow >= 4 || in_.require.contains(Category::Case)))
            seedCases_.push_back(c);
    if (seedCases_.empty() && !cases_.empty()) seedCases_.push_back(cases_.front());
}

const Motherboard* Optimizer::pickBoard(const Cpu& cpu, const Case& pc, const MemoryKit& mem) const {
    const Motherboard* fallback = nullptr;
    for (const Motherboard* m : boards_) {  // cheapest first
        if (m->socket != cpu.socket || !pc.supportsBoard(m->formFactor) || m->memType != mem.type ||
            m->dimmSlots < mem.modules || m->maxMemGb < mem.capacityGb ||
            std::find(cpu.chipsets.begin(), cpu.chipsets.end(), m->chipset) == cpu.chipsets.end())
            continue;
        const Chipset* ch = db_.chipset(m->chipset);
        if (ch && ch->memOc) return m;  // EXPO/XMP so the kit runs at its rated speed
        if (!fallback) fallback = m;
    }
    return fallback;
}

const MemoryKit* Optimizer::pickMemory(const Motherboard& board) const {
    // cheapest kit at the target size that runs at a decent speed, else the cheapest that fits
    const MemoryKit* any = nullptr;
    for (const MemoryKit* m : mems_) {
        if (m->type != board.memType || m->modules > board.dimmSlots || m->capacityGb > board.maxMemGb) continue;
        if (m->speedMts >= 6000 && m->capacityGb == memGb_) return m;
        if (!any) any = m;
    }
    return any;
}

std::optional<std::string> Optimizer::pickCooler(const Build& b) const {
    Build boxed = b;
    boxed.cooler.clear();
    ResolvedBuild rb = resolve(boxed, db_);
    if (!rb.cpu || !rb.pcCase) return std::nullopt;
    Scenario s0;
    // the bundled cooler costs nothing; use it when it holds the CPU (quiet builds still look further)
    if (rb.boxCooler && !in_.preferQuiet && in_.maxNoiseDba <= 0 &&
        !in_.require.contains(Category::Cooler) && !sim_.thermal(rb, s0, rb.cpu->gamingPowerW, 0).throttles)
        return std::string{};
    std::vector<const Cooler*> cs = coolers_;
    if (in_.preferQuiet || in_.maxNoiseDba > 0)
        std::stable_sort(cs.begin(), cs.end(), [](auto* x, auto* y) {
            return x->price.usd + x->noiseDba * 2 < y->price.usd + y->noiseDba * 2;
        });
    for (const Cooler* c : cs) {
        if (!c->supportsSocket(rb.cpu->socket)) continue;
        if (c->isAio()) {
            if (std::max({rb.pcCase->radTopMm, rb.pcCase->radFrontMm, rb.pcCase->radSideMm}) < c->radiatorMm) continue;
        } else if (c->heightMm + db_.rules.coolerHeightMarginMm > rb.pcCase->maxCoolerMm) {
            continue;
        }
        rb.cooler = c;
        if (!sim_.thermal(rb, s0, rb.cpu->gamingPowerW, 0).throttles) return c->id;
    }
    return std::nullopt;
}

const Psu* Optimizer::pickPsu(const Build& b) const {
    const ResolvedBuild rb = resolve(b, db_);
    if (!rb.pcCase) return nullptr;
    const double minW = sim_.psuMinimum(rb);
    for (const Psu* p : psus_)
        if (p->wattageW >= minW && rb.pcCase->supportsPsu(p->formFactor) && p->lengthMm <= rb.pcCase->psuMaxMm &&
            (!rb.gpu || rb.gpu->conn12v2x6 == 0 || p->native12v2x6 >= 1) &&
            (!rb.gpu || rb.gpu->connPcie8 <= p->pcie8Count))
            return p;
    return nullptr;
}

bool Optimizer::repair(Build& b) const {
    const Cpu* cpu = db_.cpu(b.cpu);
    const Case* pc = db_.pcCase(b.pcCase);
    if (!cpu || !pc) return false;
    const MemoryKit* mem = b.memory.empty() ? nullptr : db_.memoryKit(b.memory.front());
    const Motherboard* board = db_.motherboard(b.motherboard);
    const bool boardOk = board && board->socket == cpu->socket && pc->supportsBoard(board->formFactor) &&
                         std::find(cpu->chipsets.begin(), cpu->chipsets.end(), board->chipset) != cpu->chipsets.end() &&
                         (!mem || (mem->type == board->memType && mem->modules <= board->dimmSlots));
    if (!boardOk) {
        if (!mem) return false;
        board = pickBoard(*cpu, *pc, *mem);
        if (!board) {
            // a different memory type (DDR4 board) or slot count may be needed
            for (const Motherboard* m : boards_) {
                if (m->socket != cpu->socket || !pc->supportsBoard(m->formFactor) ||
                    std::find(cpu->chipsets.begin(), cpu->chipsets.end(), m->chipset) == cpu->chipsets.end())
                    continue;
                if (const MemoryKit* k = pickMemory(*m)) {
                    board = m;
                    mem = k;
                    b.memory = {k->id};
                    break;
                }
            }
        }
        if (!board) return false;
        b.motherboard = board->id;
    }
    // cooler (or the box cooler when the slot is empty): keep it if it still fits and holds the CPU
    {
        const ResolvedBuild rb = resolve(b, db_);
        bool keep = false;
        if (const Cooler* c = rb.cooler)
            keep = c->supportsSocket(cpu->socket) &&
                   (c->isAio() ? std::max({pc->radTopMm, pc->radFrontMm, pc->radSideMm}) >= c->radiatorMm
                               : c->heightMm + db_.rules.coolerHeightMarginMm <= pc->maxCoolerMm);
        else
            keep = rb.boxCooler != nullptr && !in_.require.contains(Category::Cooler);
        if (keep) keep = !sim_.thermal(rb, Scenario{}, cpu->gamingPowerW, 0).throttles;
        if (!keep) {
            const auto c = pickCooler(b);
            if (!c) return false;
            b.cooler = *c;
        }
    }
    // PSU: keep if it still covers the minimum and connectors
    {
        const ResolvedBuild rb = resolve(b, db_);
        const Psu* p = rb.psu;
        const bool ok = p && p->wattageW >= sim_.psuMinimum(rb) && pc->supportsPsu(p->formFactor) &&
                        p->lengthMm <= pc->psuMaxMm && (!rb.gpu || rb.gpu->conn12v2x6 == 0 || p->native12v2x6 >= 1) &&
                        (!rb.gpu || rb.gpu->connPcie8 <= p->pcie8Count);
        if (!ok) {
            const Psu* np = pickPsu(b);
            if (!np) return false;
            b.psu = np->id;
        }
    }
    return true;
}

double Optimizer::price(const Build& b) const {
    double t = 0;
    for (const auto& [cat, part] : partsOf(resolve(b, db_))) t += part->price.usd;
    return t;
}

Optimizer::Eval Optimizer::evaluate(const Build& b) {
    Eval e;
    if (price(b) > in_.budgetUsd) return e;
    if (!rules_.check(b).valid()) return e;
    ++evaluated_;
    e.r = sim_.run(b, quick_);
    if (!e.r.complete) return e;
    if (e.r.memory.totalGb < memGb_ || e.r.storage.totalGb < driveGb_) return e;
    if (in_.maxNoiseDba > 0 && e.r.noise.dba > in_.maxNoiseDba) return e;
    if (in_.maxPeakPowerW > 0 && e.r.power.peakW > in_.maxPeakPowerW) return e;
    e.ok = true;
    e.objective = optimizeObjective(e.r, in_);
    return e;
}

void Optimizer::localSearch(Build& b, Eval& e, bool lockCpuGpu) {
    auto alternatives = [&](Category c) {
        std::vector<std::string> ids;
        auto add = [&](const auto& v) {
            for (const auto* p : v) ids.push_back(p ? p->id : std::string{});
        };
        switch (c) {
        case Category::Cpu: add(cpus_); break;
        case Category::Gpu: add(gpus_); break;
        case Category::Motherboard: add(boards_); break;
        case Category::Memory: add(mems_); break;
        case Category::Storage: add(drives_); break;
        case Category::Psu: add(psus_); break;
        case Category::Case: add(cases_); break;
        case Category::Cooler:
            ids.push_back({});  // box cooler
            add(coolers_);
            break;
        }
        return ids;
    };
    for (int pass = 0; pass < 6; ++pass) {
        bool improved = false;
        for (Category c : kAllCategories) {
            if (auto it = in_.require.find(c); it != in_.require.end() && !it->second.empty()) continue;
            if (lockCpuGpu && (c == Category::Cpu || c == Category::Gpu)) continue;
            Build bestB = b;
            Eval bestE = e;
            for (const std::string& id : alternatives(c)) {
                Build n = RuleEngine::withPart(b, c, id);
                if (c == Category::Gpu && id.empty()) {
                    if (!in_.requireGpu) n.gpu.clear();
                    else continue;
                }
                if (c == Category::Cooler && id.empty()) n.cooler.clear();
                if (n == b) continue;
                if (!repair(n)) continue;
                Eval ne = evaluate(n);
                if (ne.ok && ne.objective > bestE.objective + 1e-9) {
                    bestE = std::move(ne);
                    bestB = std::move(n);
                }
            }
            if (!(bestB == b)) {
                b = std::move(bestB);
                e = std::move(bestE);
                improved = true;
            }
        }
        if (!improved) break;
    }
}

OptimizeResult Optimizer::run() {
    OptimizeResult out;
    if (cpus_.empty() || gpus_.empty() || mems_.empty() || drives_.empty() || psus_.empty() || seedCases_.empty() ||
        coolers_.empty()) {
        out.explanation.push_back(
            "No parts in the catalog meet these constraints (check required parts, brands and minimum sizes).");
        return out;
    }

    // ---- phase 1: seeds
    struct Seed {
        Build b;
        Eval e;
    };
    std::vector<Seed> seeds;
    const Storage* drive = drives_.front();
    for (const Case* pc : seedCases_) {
        for (const Cpu* cpu : cpus_) {
            const MemoryKit* mem0 = nullptr;
            for (const MemoryKit* m : mems_)
                if (m->capacityGb == memGb_ && m->speedMts >= 6000) {
                    mem0 = m;
                    break;
                }
            if (!mem0) mem0 = mems_.front();
            const Motherboard* board = pickBoard(*cpu, *pc, *mem0);
            const MemoryKit* mem = mem0;
            if (!board) {  // e.g. only DDR4 boards for this CPU, or a kit with too many modules
                Build t;
                t.cpu = cpu->id;
                t.pcCase = pc->id;
                t.memory = {mem0->id};
                if (!repair(t)) continue;
                board = db_.motherboard(t.motherboard);
                mem = db_.memoryKit(t.memory.front());
            }
            for (const Gpu* gpu : gpus_) {
                if (gpu && (gpu->lengthMm > pc->maxGpuMm - 10 || std::ceil(gpu->slots) > pc->expansionSlots)) continue;
                const double fixed = cpu->price.usd + board->price.usd + mem->price.usd + drive->price.usd +
                                     pc->price.usd + (gpu ? gpu->price.usd : 0.0);
                if (fixed > in_.budgetUsd) continue;
                Build b;
                b.cpu = cpu->id;
                b.gpu = gpu ? gpu->id : "";
                b.motherboard = board->id;
                b.memory = {mem->id};
                b.storage = {drive->id};
                b.pcCase = pc->id;
                if (!repair(b)) continue;
                Eval e = evaluate(b);
                if (e.ok) seeds.push_back({std::move(b), std::move(e)});
            }
        }
    }
    if (seeds.empty()) {
        out.explanation.push_back(std::format(
            "No complete, compatible build fits {} with these constraints. Try a higher budget or fewer "
            "constraints (memory and GPUs cost 2-6x their 2025 prices).",
            money(in_.budgetUsd)));
        out.evaluated = evaluated_;
        return out;
    }
    std::sort(seeds.begin(), seeds.end(), [](const Seed& a, const Seed& b) { return a.e.objective > b.e.objective; });

    // ---- phase 2: local search. The top seeds search every slot; the alternatives keep their
    // CPU/GPU pair (otherwise they converge on the winner) and refine the supporting parts.
    std::vector<Seed> finals;
    std::set<std::pair<std::string, std::string>> started;
    const size_t freeSearches = 3;
    const size_t want = static_cast<size_t>(std::max(0, in_.runnersUp)) + freeSearches + 1;
    for (Seed& s : seeds) {
        if (started.size() >= want) break;
        if (!started.insert({s.b.cpu, s.b.gpu}).second) continue;
        localSearch(s.b, s.e, started.size() > freeSearches);
        finals.push_back(s);
    }
    std::sort(finals.begin(), finals.end(), [](const Seed& a, const Seed& b) { return a.e.objective > b.e.objective; });

    auto toCandidate = [&](const Seed& s) {
        OptimizeCandidate c;
        c.build = s.b;
        c.objective = s.e.objective;
        c.targetScore = Advisor::targetScore(s.e.r, in_.scenario.workload);
        c.totalUsd = s.e.r.cost.totalUsd;
        c.suiteFps = s.e.r.suite.fps;
        c.noiseDba = s.e.r.noise.dba;
        c.peakW = s.e.r.power.peakW;
        return c;
    };
    std::set<std::pair<std::string, std::string>> seen;
    for (const Seed& s : finals) {
        if (!seen.insert({s.b.cpu, s.b.gpu}).second) continue;  // local search can converge on the same pair
        if (!out.found) {
            out.found = true;
            out.best = toCandidate(s);
        } else if (static_cast<int>(out.runnersUp.size()) < in_.runnersUp) {
            out.runnersUp.push_back(toCandidate(s));
        }
    }
    out.evaluated = evaluated_;

    // ---- explanation
    const Workload w = in_.scenario.workload;
    const std::string res{toString(in_.scenario.res)};
    std::string label = std::format("{} {} {}", toString(w), res, money(in_.budgetUsd));
    out.best.build.name = "Optimized: " + label;
    out.best.build.budgetUsd = in_.budgetUsd;
    for (size_t i = 0; i < out.runnersUp.size(); ++i) {
        out.runnersUp[i].build.name = std::format("Alternative {}: {}", i + 1, label);
        out.runnersUp[i].build.budgetUsd = in_.budgetUsd;
    }
    Scenario full = in_.scenario;
    full.priceMonthsAhead = 0;
    const SimResult r = sim_.run(out.best.build, full);
    const ResolvedBuild rb = resolve(out.best.build, db_);
    out.explanation.push_back(std::format("Best {} score found within {}: total {} ({} builds simulated).",
                                          toString(w), money(in_.budgetUsd), money(r.cost.totalUsd), evaluated_));
    if (rb.gpu)
        out.explanation.push_back(std::format("{} gives about {:.0f} fps (suite average) at {}; {}.", rb.gpu->model,
                                              r.suite.fps, res, r.scores.targetResolution));
    else
        out.explanation.push_back("No discrete GPU: the CPU's integrated graphics drive the display.");
    out.explanation.push_back(std::format("{} on a {} board with {} GB DDR{}-{}.", rb.cpu->model, rb.board->chipset,
                                          r.memory.totalGb, rb.memory.front()->type.ends_with('4') ? 4 : 5,
                                          r.memory.effectiveMts));
    out.explanation.push_back(std::format("{} keeps the CPU at about {:.0f} degC under full load; {} covers the "
                                          "{:.0f} W minimum.",
                                          r.thermal.coolerName, r.thermal.cpuTempLoadC, rb.psu->displayName(),
                                          r.power.psuMinW));
    if (!out.runnersUp.empty()) {
        const auto& alt = out.runnersUp.front();
        const double dScore = out.best.targetScore - alt.targetScore;
        out.explanation.push_back(std::format(
            "Next best: {} + {} for {} ({}).", db_.cpu(alt.build.cpu)->model,
            alt.build.gpu.empty() ? "iGPU" : db_.gpu(alt.build.gpu)->model, money(alt.totalUsd),
            dScore < 0.05 ? "about the same score" : std::format("{:.1f} points lower", dScore)));
    }

    // ---- which limits bind
    const double left = in_.budgetUsd - r.cost.totalUsd;
    if (left < 0.05 * in_.budgetUsd)
        out.limits.push_back(std::format("Budget: {} of {} used. More money would buy more performance.",
                                         money(r.cost.totalUsd), money(in_.budgetUsd)));
    else
        out.limits.push_back(std::format("Budget: {} left over. Spending it would not raise the score enough to be "
                                         "worth it with these constraints.",
                                         money(left)));
    if (in_.maxNoiseDba > 0 && r.noise.dba > in_.maxNoiseDba - 1.5)
        out.limits.push_back(std::format("Noise: {:.1f} dBA against a {:.0f} dBA limit.", r.noise.dba, in_.maxNoiseDba));
    if (in_.maxPeakPowerW > 0 && r.power.peakW > in_.maxPeakPowerW * 0.92)
        out.limits.push_back(
            std::format("Power: {:.0f} W peak against a {:.0f} W limit.", r.power.peakW, in_.maxPeakPowerW));
    for (const auto& [cat, id] : in_.require)
        if (!id.empty())
            out.limits.push_back(std::format("Required {}: {}.", toString(cat), id));
    if (!in_.cpuBrand.empty()) out.limits.push_back("CPU brand: " + in_.cpuBrand + ".");
    if (!in_.gpuBrand.empty()) out.limits.push_back("GPU brand: " + in_.gpuBrand + ".");
    return out;
}

}  // namespace

OptimizeResult optimize(const Database& db, const OptimizeInput& in) {
    Optimizer o(db, in);
    return o.run();
}

}  // namespace ssembl

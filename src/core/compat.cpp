#include "ssembl/compat.hpp"

#include <algorithm>
#include <cmath>
#include <format>

namespace ssembl {

std::string_view toString(Severity s) {
    switch (s) {
    case Severity::Error: return "error";
    case Severity::Warning: return "warning";
    case Severity::Info: return "info";
    }
    return "info";
}

int CheckResult::count(Severity s) const {
    return static_cast<int>(std::count_if(issues.begin(), issues.end(), [&](const Issue& i) { return i.severity == s; }));
}
bool CheckResult::has(const std::string& id) const {
    return std::any_of(issues.begin(), issues.end(), [&](const Issue& i) { return i.ruleId == id; });
}
bool CheckResult::has(const std::string& id, Severity s) const {
    return std::any_of(issues.begin(), issues.end(),
                       [&](const Issue& i) { return i.ruleId == id && i.severity == s; });
}

const std::vector<RuleInfo>& ruleCatalog() {
    static const std::vector<RuleInfo> rules = {
        {"CMP-01", "CPU socket matches the motherboard socket", "Error"},
        {"CMP-02", "CPU supported by the board chipset; BIOS update needed", "Warning"},
        {"CMP-03", "Memory type matches the board", "Error"},
        {"CMP-04", "Module count and capacity within board limits", "Error"},
        {"CMP-05", "Effective memory speed; 4-DIMM penalty; single channel", "Warning/Info"},
        {"CMP-06", "EXPO/XMP and CPU overclocking by chipset", "Info"},
        {"CMP-07", "Board form factor and back-connect supported by the case", "Error"},
        {"CMP-08", "GPU length fits the case (minus front radiator)", "Error"},
        {"CMP-09", "GPU slot width fits the case expansion slots", "Error"},
        {"CMP-10", "Air cooler height fits the case", "Error/Warning"},
        {"CMP-11", "Radiator size supported at the chosen position", "Error/Warning"},
        {"CMP-12", "RAM height vs air cooler clearance", "Warning"},
        {"CMP-13", "Cooler supports the CPU socket", "Error"},
        {"CMP-14", "PSU form factor and length fit the case", "Error"},
        {"CMP-15", "PSU wattage covers the computed minimum", "Error/Warning"},
        {"CMP-16", "GPU power connectors available on the PSU", "Error/Warning"},
        {"CMP-17", "CPU EPS power connectors", "Error/Info"},
        {"CMP-18", "Graphics output available (GPU or iGPU)", "Error"},
        {"CMP-19", "PCIe link speed for GPU and Gen5 SSD", "Info"},
        {"CMP-20", "M.2 drive count within board M.2 slots", "Error"},
        {"CMP-21", "Cooler can hold the CPU below Tjmax", "Warning"},
        {"CMP-22", "At least one storage drive (OS drive)", "Error"},
    };
    return rules;
}

namespace {

std::string mm(double v) { return std::format("{:.0f} mm", v); }

/// Cheapest catalog parts that satisfy `pred`, up to n ids.
template <class T, class Pred>
std::vector<std::string> cheapest(const std::vector<T>& items, Pred pred, size_t n = 3) {
    std::vector<const T*> ok;
    for (const auto& x : items)
        if (pred(x)) ok.push_back(&x);
    std::sort(ok.begin(), ok.end(), [](auto* a, auto* b) { return a->price.usd < b->price.usd; });
    std::vector<std::string> out;
    for (size_t i = 0; i < ok.size() && i < n; ++i) out.push_back(ok[i]->id);
    return out;
}

std::string names(const Database& db, Category c, const std::vector<std::string>& ids) {
    std::string s;
    for (size_t i = 0; i < ids.size(); ++i) {
        const PartBase* p = db.part(c, ids[i]);
        if (!p) continue;
        if (!s.empty()) s += i + 1 == ids.size() ? " or " : ", ";
        s += p->displayName() + std::format(" (${:.0f})", p->price.usd);
    }
    return s;
}

}  // namespace

CheckResult RuleEngine::check(const Build& b, bool requireComplete) const {
    CheckResult res;
    const Rules& R = db_.rules;
    const ResolvedBuild rb = resolve(b, db_);
    auto add = [&](std::string id, Severity sev, std::string msg, std::string fix, std::vector<std::string> parts,
                   std::vector<std::string> sugg = {}) {
        res.issues.push_back(Issue{std::move(id), sev, std::move(msg), std::move(fix), std::move(parts), std::move(sugg)});
    };

    for (const auto& id : rb.unknownIds)
        add("MISSING", Severity::Error, "Part not in catalog: " + id,
            "Pick a replacement from the catalog; the saved build refers to a part this catalog version lacks.", {id});

    if (requireComplete) {
        auto need = [&](bool present, const char* slot, const char* fix) {
            if (!present) add("MISSING", Severity::Error, std::string("No ") + slot + " selected", fix, {});
        };
        need(rb.cpu, "CPU", "Choose a CPU.");
        need(rb.board, "motherboard", "Choose a motherboard with the same socket as the CPU.");
        need(!rb.memory.empty(), "memory", "Choose a memory kit (32 GB DDR5 is the usual gaming choice).");
        need(rb.psu, "power supply", "Choose a PSU at or above the computed minimum wattage.");
        need(rb.pcCase, "case", "Choose a case that supports the motherboard size.");
        if (rb.cpu && !rb.cooler && !rb.cpu->coolerIncluded)
            add("MISSING", Severity::Error, "No CPU cooler selected and " + rb.cpu->model + " has no bundled cooler",
                "Choose an air cooler or AIO.", {rb.cpu->id},
                cheapest(db_.coolers, [&](const Cooler& c) { return c.supportsSocket(rb.cpu->socket); }));
    }

    const Chipset* chip = rb.board ? db_.chipset(rb.board->chipset) : nullptr;

    // CMP-01 socket
    if (rb.cpu && rb.board && rb.cpu->socket != rb.board->socket) {
        add("CMP-01", Severity::Error,
            std::format("{} uses socket {} but {} is {}", rb.cpu->model, rb.cpu->socket, rb.board->model,
                        rb.board->socket),
            "Choose a motherboard with socket " + rb.cpu->socket + ".", {rb.cpu->id, rb.board->id},
            cheapest(db_.motherboards, [&](const Motherboard& m) { return m.socket == rb.cpu->socket; }));
    }

    // CMP-02 chipset support / BIOS
    if (rb.cpu && rb.board && rb.cpu->socket == rb.board->socket) {
        const auto& cs = rb.cpu->chipsets;
        if (std::find(cs.begin(), cs.end(), rb.board->chipset) == cs.end()) {
            add("CMP-02", Severity::Warning,
                std::format("{} is not listed as supported on {} boards", rb.cpu->model, rb.board->chipset),
                "Check the board's CPU support list or choose a board with a listed chipset.",
                {rb.cpu->id, rb.board->id});
        }
        const auto& bu = rb.cpu->biosUpdateChipsets;
        if (std::find(bu.begin(), bu.end(), rb.board->chipset) != bu.end()) {
            add("CMP-02", Severity::Warning,
                std::format("{} boards may ship with a BIOS older than {} needs", rb.board->chipset, rb.cpu->model),
                "Make sure the board has BIOS flashback or a recent BIOS" +
                    (rb.cpu->biosNote.empty() ? std::string(".") : " (" + rb.cpu->biosNote + ")."),
                {rb.cpu->id, rb.board->id});
        }
    }

    // CMP-03 memory type
    if (rb.board) {
        for (auto* m : rb.memory)
            if (m->type != rb.board->memType)
                add("CMP-03", Severity::Error,
                    std::format("{} is {} but {} takes {}", m->model, m->type, rb.board->model, rb.board->memType),
                    "Choose " + rb.board->memType + " memory.", {m->id, rb.board->id});
    }
    if (rb.cpu) {
        for (auto* m : rb.memory)
            if (!rb.cpu->supportsMem(m->type))
                add("CMP-03", Severity::Error, std::format("{} does not support {}", rb.cpu->model, m->type),
                    "Choose DDR5 memory.", {m->id, rb.cpu->id});
    }

    // CMP-04 module count and capacity
    if (rb.board && !rb.memory.empty()) {
        if (rb.moduleCount() > rb.board->dimmSlots)
            add("CMP-04", Severity::Error,
                std::format("{} memory modules but {} has {} DIMM slots", rb.moduleCount(), rb.board->model,
                            rb.board->dimmSlots),
                "Use fewer, larger modules (for example one 2x32 GB kit).", {rb.board->id});
        if (rb.memoryGb() > rb.board->maxMemGb)
            add("CMP-04", Severity::Error,
                std::format("{} GB of memory exceeds the board maximum of {} GB", rb.memoryGb(), rb.board->maxMemGb),
                "Reduce total memory.", {rb.board->id});
    }

    // CMP-05 effective speed
    const MemoryConfig mem = memoryConfig(rb, db_);
    if (!rb.memory.empty()) {
        const int kit = rb.memory.front()->speedMts;
        if (mem.effectiveMts < kit)
            add("CMP-05", Severity::Warning,
                std::format("Memory runs at {} MT/s instead of its rated {} MT/s{}", mem.effectiveMts, kit,
                            mem.twoDpc ? " (4 modules: two per channel)" : (!mem.profileAvailable ? " (no EXPO/XMP on this chipset)" : "")),
                mem.twoDpc ? "Use one 2-module kit of the capacity you need for full speed."
                           : "A board with a higher memory rating or EXPO/XMP support runs the kit at full speed.",
                {rb.memory.front()->id});
        if (mem.singleChannel)
            add("CMP-05", Severity::Warning, "A single memory module runs in single-channel mode",
                "Use a 2-module kit: single channel costs 10-20% in CPU-bound games and hurts 1% lows.",
                {rb.memory.front()->id});
        if (mem.mixedKits)
            add("CMP-05", Severity::Warning, "Mixing different memory kits often fails at rated speed",
                "Use one kit with the total capacity you need.", {});
        if (rb.cpu && mem.effectiveMts > rb.cpu->memOfficialMts)
            add("CMP-05", Severity::Info,
                std::format("Memory at {} MT/s is above the CPU's official {} MT/s and relies on EXPO/XMP",
                            mem.effectiveMts, rb.cpu->memOfficialMts),
                "Enable EXPO/XMP in the BIOS; this is normal and supported by the board.", {});
        if (rb.memoryGb() > 0 && rb.memoryGb() < 32)
            add("CMP-05", Severity::Info, std::format("{} GB of memory is tight for new games in 2026", rb.memoryGb()),
                "32 GB avoids stutter in memory-heavy games; 16 GB still works for esports titles.", {});
    }

    // CMP-06 chipset features
    if (chip) {
        if (!chip->memOc)
            add("CMP-06", Severity::Info, rb.board->chipset + " boards cannot load EXPO/XMP memory profiles",
                "Memory runs at the CPU's official speed; choose B860/Z890 for faster memory.", {rb.board->id});
        const bool unlocked = rb.cpu && (rb.cpu->socket == "AM5" || rb.cpu->model.find("K") != std::string::npos);
        if (rb.cpu && !chip->cpuOc && unlocked)
            add("CMP-06", Severity::Info, rb.board->chipset + " does not allow CPU overclocking",
                "Stock performance is unaffected; an overclocking chipset is only worth it if you tune.",
                {rb.board->id});
        if (rb.cpu && chip->cpuOc && !unlocked)
            add("CMP-06", Severity::Info, rb.board->chipset + " overclocking features go unused with a locked CPU",
                "A cheaper chipset gives the same performance.", {rb.board->id});
    }

    // CMP-07 form factor
    if (rb.board && rb.pcCase) {
        if (!rb.pcCase->supportsBoard(rb.board->formFactor))
            add("CMP-07", Severity::Error,
                std::format("{} does not fit a {} motherboard", rb.pcCase->model, rb.board->formFactor),
                "Choose a case that supports " + rb.board->formFactor + ".", {rb.board->id, rb.pcCase->id},
                cheapest(db_.cases, [&](const Case& c) { return c.supportsBoard(rb.board->formFactor); }));
        if (rb.board->backConnect && !rb.pcCase->backConnect)
            add("CMP-07", Severity::Error,
                rb.board->model + " is a back-connect board and " + rb.pcCase->model + " has no rear cut-outs",
                "Choose a back-connect ready case.", {rb.board->id, rb.pcCase->id},
                cheapest(db_.cases, [&](const Case& c) {
                    return c.backConnect && c.supportsBoard(rb.board->formFactor);
                }));
    }

    const std::string radPos = rb.radiatorPosition(rb.radiatorRequest);

    // CMP-08 GPU length
    if (rb.gpu && rb.pcCase) {
        double limit = rb.pcCase->maxGpuMm;
        std::string why;
        if (radPos == "front") {
            limit = rb.pcCase->maxGpuFrontRadMm > 0
                        ? rb.pcCase->maxGpuFrontRadMm
                        : rb.pcCase->maxGpuMm - std::max(R.frontRadiatorThicknessMm, rb.cooler->radiatorThicknessMm - 25);
            why = " with the front radiator";
        }
        if (rb.gpu->lengthMm > limit)
            add("CMP-08", Severity::Error,
                std::format("{} is {} long; {} takes {}{}", rb.gpu->model, mm(rb.gpu->lengthMm), rb.pcCase->model,
                            mm(limit), why),
                std::format("Choose a case with at least {} GPU clearance{}.", mm(rb.gpu->lengthMm),
                            radPos == "front" ? " or mount the radiator on top" : ""),
                {rb.gpu->id, rb.pcCase->id},
                cheapest(db_.cases, [&](const Case& c) {
                    return c.maxGpuMm >= rb.gpu->lengthMm + 10 && (!rb.board || c.supportsBoard(rb.board->formFactor));
                }));
        else if (rb.gpu->lengthMm > limit - 10)
            add("CMP-08", Severity::Warning,
                std::format("{} leaves under 10 mm of GPU clearance in {}", rb.gpu->model, rb.pcCase->model),
                "Check the exact partner card length; cable routing may be tight.", {rb.gpu->id, rb.pcCase->id});
    }

    // CMP-09 GPU slots
    if (rb.gpu && rb.pcCase) {
        const int need = static_cast<int>(std::ceil(rb.gpu->slots));
        int avail = rb.pcCase->expansionSlots;
        if (rb.board && (rb.board->formFactor == "ITX")) avail = std::min(avail, 3);
        if (need > avail)
            add("CMP-09", Severity::Error,
                std::format("{} needs {} slots but {} offers {}", rb.gpu->model, need, rb.pcCase->model, avail),
                "Choose a slimmer card or a larger case.", {rb.gpu->id, rb.pcCase->id});
    }

    // CMP-10 air cooler height
    const double coolerH = rb.cooler && !rb.cooler->isAio() ? rb.cooler->heightMm
                           : (!rb.cooler && rb.boxCooler ? rb.boxCooler->heightMm : 0.0);
    if (coolerH > 0 && rb.pcCase) {
        double h = coolerH;
        // CMP-12 interaction: raising the front fan over tall RAM adds height
        if (rb.cooler && rb.cooler->ramClearanceMm && !rb.memory.empty()) {
            const double ramH = rb.memory.front()->heightMm;
            if (ramH > *rb.cooler->ramClearanceMm) h += ramH - *rb.cooler->ramClearanceMm;
        }
        const double limit = rb.pcCase->maxCoolerMm;
        if (h + R.coolerHeightMarginMm > limit)
            add("CMP-10", Severity::Error,
                std::format("Cooler height {} (+{} mm margin) exceeds {}'s limit of {}", mm(h),
                            R.coolerHeightMarginMm, rb.pcCase->model, mm(limit)),
                "Choose a shorter cooler or a 240/280 AIO.", {rb.cooler ? rb.cooler->id : "", rb.pcCase->id},
                cheapest(db_.coolers, [&](const Cooler& c) {
                    return !c.isAio() && c.heightMm + R.coolerHeightMarginMm <= limit &&
                           (!rb.cpu || c.supportsSocket(rb.cpu->socket));
                }));
        else if (h + R.coolerHeightWarnMarginMm > limit)
            add("CMP-10", Severity::Warning,
                std::format("Cooler height {} leaves under {} mm to the side panel", mm(h), R.coolerHeightWarnMarginMm),
                "It fits on paper; check measured clearance in reviews.", {rb.pcCase->id});
    }

    // CMP-11 radiator
    if (rb.cooler && rb.cooler->isAio() && rb.pcCase) {
        const int size = rb.cooler->radiatorMm;
        int max = 0;
        if (radPos == "top") max = rb.pcCase->radTopMm;
        else if (radPos == "front") max = rb.pcCase->radFrontMm;
        else if (radPos == "side") max = rb.pcCase->radSideMm;
        if (radPos.empty() || max < size)
            add("CMP-11", Severity::Error,
                std::format("{} has no mount for a {} mm radiator{}", rb.pcCase->model, size,
                            radPos.empty() ? "" : " at the " + radPos),
                "Choose a case with radiator support or an air cooler.", {rb.cooler->id, rb.pcCase->id},
                cheapest(db_.cases, [&](const Case& c) {
                    return std::max({c.radTopMm, c.radFrontMm, c.radSideMm}) >= size &&
                           (!rb.board || c.supportsBoard(rb.board->formFactor));
                }));
        if (radPos == "top" && rb.cooler->radiatorThicknessMm > 55 && !rb.memory.empty() &&
            rb.memory.front()->heightMm > R.lowProfileRamMm + 5)
            add("CMP-11", Severity::Warning,
                std::format("A {} mm thick top radiator may hit {} mm tall RAM", rb.cooler->radiatorThicknessMm,
                            rb.memory.front()->heightMm),
                "Check top clearance or mount the radiator at the front.", {rb.cooler->id});
        if (rb.pcCase->maxCoolerMm < 80)
            add("CMP-11", Severity::Warning, "Small-form-factor case: check AIO pump block and tubing clearance",
                "Compact cases often fit only low-profile pumps.", {rb.cooler->id, rb.pcCase->id});
    }

    // CMP-12 RAM height vs air cooler
    if (rb.cooler && rb.cooler->type == "air" && rb.cooler->ramClearanceMm && !rb.memory.empty()) {
        const double ramH = rb.memory.front()->heightMm;
        if (ramH > *rb.cooler->ramClearanceMm)
            add("CMP-12", Severity::Warning,
                std::format("{} mm RAM is taller than {}'s {} mm clearance", ramH, rb.cooler->model,
                            *rb.cooler->ramClearanceMm),
                "Raise the front fan (adds height, checked above) or choose low-profile RAM.",
                {rb.cooler->id, rb.memory.front()->id});
    }

    // CMP-13 cooler socket
    if (rb.cooler && rb.cpu && !rb.cooler->supportsSocket(rb.cpu->socket))
        add("CMP-13", Severity::Error, rb.cooler->model + " has no mounting kit for " + rb.cpu->socket,
            "Choose a cooler that lists " + rb.cpu->socket + ".", {rb.cooler->id, rb.cpu->id});

    // CMP-14 PSU fit
    if (rb.psu && rb.pcCase) {
        if (!rb.pcCase->supportsPsu(rb.psu->formFactor))
            add("CMP-14", Severity::Error,
                std::format("{} takes {} power supplies, not {}", rb.pcCase->model,
                            rb.pcCase->psuTypes.empty() ? "no" : rb.pcCase->psuTypes.front(), rb.psu->formFactor),
                "Choose an SFX/SFX-L PSU.", {rb.psu->id, rb.pcCase->id},
                cheapest(db_.psus, [&](const Psu& p) { return rb.pcCase->supportsPsu(p.formFactor); }));
        else if (rb.psu->lengthMm > rb.pcCase->psuMaxMm)
            add("CMP-14", Severity::Error,
                std::format("PSU length {} exceeds the case limit of {}", mm(rb.psu->lengthMm), mm(rb.pcCase->psuMaxMm)),
                "Choose a shorter PSU.", {rb.psu->id, rb.pcCase->id});
        if (rb.psu->formFactor != "ATX" && rb.pcCase->supportsPsu("ATX"))
            add("CMP-14", Severity::Info, "SFX power supply in an ATX case needs an SFX-to-ATX bracket",
                "Most SFX units include one.", {rb.psu->id});
    }

    // CMP-15 wattage
    if (rb.psu && rb.cpu) {
        double peak = 0;
        const double minW = sim_.psuMinimum(rb, &peak);
        if (rb.psu->wattageW < minW) {
            const bool hard = peak > rb.psu->wattageW * R.psuLoadError;
            add("CMP-15", hard ? Severity::Error : Severity::Warning,
                std::format("{} W PSU is below the recommended {:.0f} W (peak draw about {:.0f} W)",
                            rb.psu->wattageW, minW, peak),
                std::format("Choose a PSU of at least {:.0f} W.", minW), {rb.psu->id},
                cheapest(db_.psus, [&](const Psu& p) {
                    return p.wattageW >= minW && (!rb.pcCase || rb.pcCase->supportsPsu(p.formFactor));
                }));
        } else if (peak > rb.psu->wattageW * R.psuLoadWarn) {
            add("CMP-15", Severity::Warning,
                std::format("Peak draw about {:.0f} W is {:.0f}% of the PSU rating", peak,
                            100.0 * peak / rb.psu->wattageW),
                "A larger PSU runs cooler and quieter with more transient headroom.", {rb.psu->id});
        }
        if (rb.gpu && rb.gpu->tgpW >= 300 && rb.psu->atxVersion < 3.0)
            add("CMP-15", Severity::Warning, "Pre-ATX 3.0 PSU with a high-power GPU: transient spikes may trip it",
                "Prefer an ATX 3.1 unit.", {rb.psu->id});
    }

    // CMP-16 GPU power connectors
    if (rb.gpu && rb.psu) {
        if (rb.gpu->conn12v2x6 > 0) {
            if (rb.psu->native12v2x6 < rb.gpu->conn12v2x6) {
                if (rb.psu->pcie8Count >= R.gpu8pinAdapterMinPcie8)
                    add("CMP-16", Severity::Warning,
                        rb.gpu->model + " uses a 16-pin 12V-2x6 plug; " + rb.psu->model + " needs the 8-pin adapter",
                        "Works with the bundled adapter; a PSU with a native 12V-2x6 cable is cleaner and safer.",
                        {rb.gpu->id, rb.psu->id});
                else
                    add("CMP-16", Severity::Error,
                        rb.psu->model + " lacks the connectors to power " + rb.gpu->model,
                        "Choose an ATX 3.1 PSU with a native 12V-2x6 cable.", {rb.gpu->id, rb.psu->id},
                        cheapest(db_.psus, [&](const Psu& p) { return p.native12v2x6 >= 1 && p.wattageW >= rb.gpu->psuRecW; }));
            }
        } else if (rb.gpu->connPcie8 > rb.psu->pcie8Count) {
            add("CMP-16", Severity::Error,
                std::format("{} needs {} PCIe 8-pin cables; {} has {}", rb.gpu->model, rb.gpu->connPcie8,
                            rb.psu->model, rb.psu->pcie8Count),
                "Choose a PSU with enough PCIe 8-pin cables.", {rb.gpu->id, rb.psu->id});
        }
    }

    // CMP-17 EPS
    if (rb.cpu && rb.psu && rb.psu->epsCount < rb.cpu->epsRequired)
        add("CMP-17", Severity::Error, "The PSU lacks the CPU EPS 8-pin cables the board needs",
            "Choose a PSU with two EPS cables.", {rb.psu->id});
    if (rb.cpu && rb.board && rb.psu && rb.cpu->maxPowerW > R.highPowerCpuW && rb.board->epsConnectors > 1 &&
        rb.psu->epsCount < rb.board->epsConnectors)
        add("CMP-17", Severity::Info, "Only one EPS cable for a high-power CPU on a board with two EPS sockets",
            "One cable is enough at stock; connect both if the PSU has them.", {rb.psu->id});

    // CMP-18 graphics output
    if (rb.cpu && !rb.gpu && !rb.cpu->igpu)
        add("CMP-18", Severity::Error, rb.cpu->model + " has no integrated graphics and no GPU is selected",
            "Add a graphics card or choose a CPU with integrated graphics.", {rb.cpu->id});

    // CMP-19 PCIe links
    if (rb.gpu && (rb.board || rb.cpu)) {
        int gen = rb.gpu->pcieGen;
        if (rb.board) gen = std::min(gen, rb.board->pcieX16Gen);
        if (rb.cpu) gen = std::min(gen, rb.cpu->pcieGen);
        const int lanes = std::min(rb.gpu->pcieLanes, rb.cpu ? rb.cpu->gpuLanes : 16);
        if (lanes <= 8 && gen <= 3)
            add("CMP-19", Severity::Info,
                std::format("{} runs at PCIe 3.0 x8 here, costing a few percent (more when VRAM runs out)",
                            rb.gpu->model),
                "A board with a PCIe 4.0/5.0 x16 slot avoids the penalty.", {rb.gpu->id});
        else if (gen < rb.gpu->pcieGen)
            add("CMP-19", Severity::Info, std::format("GPU link runs at PCIe {}.0 x{}", gen, lanes),
                lanes <= 8 ? "x8 cards lose a little bandwidth at lower PCIe generations." : "No measurable impact for x16 cards.",
                {rb.gpu->id});
    }
    if (rb.board)
        for (auto* d : rb.storage)
            if (d->interface == "pcie5" && rb.board->m2Gen5 == 0)
                add("CMP-19", Severity::Info, d->model + " is a PCIe 5.0 drive; this board's M.2 slots run it at PCIe 4.0",
                    "Fine for gaming (load times differ by about 4%); a Gen4 drive costs less.", {d->id});

    // CMP-20 M.2 count
    if (rb.board && rb.m2Count() > rb.board->m2Slots)
        add("CMP-20", Severity::Error,
            std::format("{} M.2 drives but {} has {} M.2 slots", rb.m2Count(), rb.board->model, rb.board->m2Slots),
            "Use fewer, larger drives or a SATA drive for bulk storage.", {rb.board->id});
    if (rb.pcCase) {
        int bulky = 0;
        for (auto* d : rb.storage)
            if (d->formFactor == "3.5in") ++bulky;
        if (bulky > 0 && rb.pcCase->type.find("SFF") != std::string::npos)
            add("CMP-20", Severity::Error, rb.pcCase->model + " has no 3.5\" drive bay",
                "Use M.2 or 2.5\" drives.", {rb.pcCase->id});
    }

    // CMP-21 cooling capacity
    if (rb.cpu && (rb.cooler || rb.boxCooler)) {
        Scenario sc;
        const ThermalResult th = sim_.thermal(rb, sc, rb.cpu->gamingPowerW, rb.gpu ? rb.gpu->tgpW * 0.9 : 0.0);
        if (th.throttles)
            add("CMP-21", Severity::Warning,
                std::format("{} cannot hold {} at its {} W limit below {} degC; it sustains about {:.0f} W "
                            "(~{:.0f}% multithread performance)",
                            th.coolerName, rb.cpu->model, rb.cpu->maxPowerW, rb.cpu->tjmaxC, th.sustainedPowerW,
                            th.mtPerfFactor * 100),
                "Gaming is mostly unaffected; for all-core work choose a stronger cooler.",
                {rb.cooler ? rb.cooler->id : rb.cpu->id},
                cheapest(db_.coolers, [&](const Cooler& c) {
                    return c.rth <= th.rth * 0.8 && c.supportsSocket(rb.cpu->socket);
                }));
    }

    // CMP-22 storage
    if (requireComplete && rb.storage.empty())
        add("CMP-22", Severity::Error, "No storage drive: the system has nowhere to install the OS",
            "Add an NVMe SSD (1-2 TB).", {},
            cheapest(db_.storage, [](const Storage& s) { return s.isM2() && s.capacityGb >= 1000; }));

    // stable order: errors, warnings, info
    std::stable_sort(res.issues.begin(), res.issues.end(),
                     [](const Issue& x, const Issue& y) { return x.severity < y.severity; });
    // fill suggestion names into the fix text
    for (auto& i : res.issues) {
        if (i.suggestions.empty()) continue;
        Category c = Category::Case;
        if (i.ruleId == "CMP-01") c = Category::Motherboard;
        else if (i.ruleId == "CMP-10" || i.ruleId == "CMP-21" || i.ruleId == "MISSING") c = Category::Cooler;
        else if (i.ruleId == "CMP-14" || i.ruleId == "CMP-15" || i.ruleId == "CMP-16") c = Category::Psu;
        else if (i.ruleId == "CMP-22") c = Category::Storage;
        const std::string n = names(db_, c, i.suggestions);
        if (!n.empty()) i.fix += " For example: " + n + ".";
    }
    return res;
}

Build RuleEngine::withPart(const Build& b, Category c, const std::string& id) {
    Build n = b;
    switch (c) {
    case Category::Cpu: n.cpu = id; break;
    case Category::Gpu: n.gpu = id; break;
    case Category::Motherboard: n.motherboard = id; break;
    case Category::Memory:
        if (n.memory.empty()) n.memory.push_back(id);
        else n.memory.front() = id;
        break;
    case Category::Storage:
        if (n.storage.empty()) n.storage.push_back(id);
        else n.storage.front() = id;
        break;
    case Category::Psu: n.psu = id; break;
    case Category::Case: n.pcCase = id; break;
    case Category::Cooler: n.cooler = id; break;
    }
    return n;
}

std::vector<Issue> RuleEngine::conflictsIfAdded(const Build& b, Category c, const std::string& partId) const {
    const CheckResult before = check(b, false);
    const CheckResult after = check(withPart(b, c, partId), false);
    std::vector<Issue> out;
    for (const auto& i : after.issues) {
        if (i.severity != Severity::Error) continue;
        const bool existed = std::any_of(before.issues.begin(), before.issues.end(), [&](const Issue& o) {
            return o.ruleId == i.ruleId && o.message == i.message;
        });
        if (!existed) out.push_back(i);
    }
    return out;
}

}  // namespace ssembl

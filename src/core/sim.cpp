#include "ssembl/sim.hpp"

#include "ssembl/prices.hpp"

#include <algorithm>
#include <cmath>
#include <format>

namespace ssembl {

// ------------------------------------------------------------- strings ---

std::string_view toString(Quality q) {
    switch (q) {
    case Quality::Medium: return "medium";
    case Quality::High: return "high";
    case Quality::Ultra: return "ultra";
    }
    return "ultra";
}
std::string_view toString(Upscaling u) {
    switch (u) {
    case Upscaling::Off: return "off";
    case Upscaling::Quality: return "quality";
    case Upscaling::Balanced: return "balanced";
    case Upscaling::Performance: return "performance";
    }
    return "off";
}
std::string_view toString(Workload w) {
    switch (w) {
    case Workload::Gaming: return "gaming";
    case Workload::Rendering: return "rendering";
    case Workload::Mixed: return "mixed";
    }
    return "gaming";
}
std::optional<Quality> qualityFromString(std::string_view s) {
    if (s == "medium") return Quality::Medium;
    if (s == "high") return Quality::High;
    if (s == "ultra") return Quality::Ultra;
    return std::nullopt;
}
std::optional<Upscaling> upscalingFromString(std::string_view s) {
    if (s == "off") return Upscaling::Off;
    if (s == "quality") return Upscaling::Quality;
    if (s == "balanced") return Upscaling::Balanced;
    if (s == "performance") return Upscaling::Performance;
    return std::nullopt;
}
std::optional<Workload> workloadFromString(std::string_view s) {
    if (s == "gaming") return Workload::Gaming;
    if (s == "rendering" || s == "workstation" || s == "creator") return Workload::Rendering;
    if (s == "mixed") return Workload::Mixed;
    return std::nullopt;
}

namespace {
double clamp01(double v) { return std::clamp(v, 0.0, 1.0); }
double clamp100(double v) { return std::clamp(v, 0.0, 100.0); }
double roundUp(double v, double step) { return std::ceil(v / step) * step; }
std::string f1(double v) { return std::format("{:.1f}", v); }
std::string f2(double v) { return std::format("{:.2f}", v); }
}  // namespace

// -------------------------------------------------------------- memory ---

MemoryConfig memoryConfig(const ResolvedBuild& rb, const Database& db) {
    MemoryConfig m;
    if (rb.memory.empty()) return m;
    m.modules = rb.moduleCount();
    m.totalGb = rb.memoryGb();
    int kitMts = rb.memory.front()->speedMts;
    int cas = rb.memory.front()->cas;
    for (auto* k : rb.memory) {
        kitMts = std::min(kitMts, k->speedMts);
        cas = std::max(cas, k->cas);
        if (k->id != rb.memory.front()->id) m.mixedKits = true;
    }
    int eff = kitMts;
    if (rb.board) {
        eff = std::min(eff, rb.board->maxMemMts);
        const Chipset* ch = db.chipset(rb.board->chipset);
        if (ch && !ch->memOc && rb.cpu) {
            m.profileAvailable = false;
            eff = std::min(eff, rb.cpu->memOfficialMts);
        }
        if (m.modules > 2 && rb.board->dimmSlots >= 4) {
            m.twoDpc = true;
            eff = std::min(eff, db.rules.twoDpcMaxMts);
        }
    }
    if (m.mixedKits) eff = std::min(eff, rb.cpu ? rb.cpu->memOfficialMts : eff);
    // CAS scales with the clock when the kit runs below its rating
    m.effectiveMts = eff;
    m.cas = eff < kitMts ? static_cast<int>(std::round(cas * static_cast<double>(eff) / kitMts)) : cas;
    m.singleChannel = m.modules == 1;
    m.latencyNs = m.effectiveMts > 0 ? m.cas * 2000.0 / m.effectiveMts : 0;
    return m;
}

// ----------------------------------------------------------------- fps ---

double Simulator::softmin(double a, double b) const {
    const double p = db_.calib.softminP;
    if (a <= 0 || b <= 0) return 0;
    return std::pow(std::pow(a, -p) + std::pow(b, -p), -1.0 / p);
}

double Simulator::gpuRawSuiteFps(const Gpu& gpu, Resolution res, bool rt) const {
    const double obs = rt ? gpu.fpsRt.at(res) : gpu.fpsRaster.at(res);
    const Game* suite = db_.game("suite");
    // the suite tables were measured at Ultra with the reference CPU; RT adds CPU load
    const double cpuRef = (suite ? suite->cpuFpsRef : 235.0) * (rt ? db_.calib.rtCpuFactor : 1.0);
    const double p = db_.calib.softminP;
    const double ratio = std::min(obs / cpuRef, 0.97);
    return obs * std::pow(1.0 - std::pow(ratio, p), -1.0 / p);
}

double Simulator::cpuLimitedFps(const Cpu& cpu, const MemoryConfig& mem, const Game& g, const Scenario& sc,
                                std::vector<std::string>* trace) const {
    const auto& K = db_.calib;
    const double idx = cpu.gamingIndex / 100.0;
    // memory: relative to the reference kit (DDR5-6000 CL30, 10 ns)
    double memF = 1.0;
    if (mem.effectiveMts > 0) {
        const double sens = g.memSensitivity * 2.0 * (cpu.x3d ? K.x3dMemSensitivity : 1.0);
        const double refLat = K.referenceMemCas * 2000.0 / K.referenceMemMts;
        memF = std::pow(mem.effectiveMts / K.referenceMemMts, K.memSpeedExp * sens) *
               std::pow(refLat / std::max(mem.latencyNs, 1.0), K.memLatencyExp * sens);
        if (mem.singleChannel) memF *= K.singleChannelFactor;
    }
    const double cache = 1.0 + (cpu.x3d ? K.cacheBonusX3d : K.cacheBonusNonX3d) * (g.cacheSensitivity - 0.5) * 2.0;
    const double q = K.get(K.qualityCpu, std::string(toString(sc.quality)), 1.0);
    const double rt = (sc.rayTracing && g.rtFactor) ? K.rtCpuFactor : 1.0;
    const double up = sc.upscaling != Upscaling::Off ? K.upscalingCpuCost : 1.0;
    const double fps = g.cpuFpsRef * idx * memF * cache * q * rt * up;
    if (trace) {
        trace->push_back(std::format("CPU-limited: {} fps ({} with reference CPU) x gaming index {} x memory {} "
                                     "x cache {} x quality {}{}{} = {} fps",
                                     f1(fps), f1(g.cpuFpsRef), f2(idx), f2(memF), f2(cache), f2(q),
                                     rt < 1 ? std::format(" x RT CPU load {}", f2(rt)) : std::string(), up < 1 ? " x upscaler 0.98" : "",
                                     f1(fps)));
        if (mem.singleChannel) trace->push_back("Single memory module: single-channel penalty applied");
    }
    return fps;
}

double Simulator::gpuLimitedFps(const Gpu& gpu, const ResolvedBuild& rb, const Game& g, const Scenario& sc,
                                bool* vramShort, std::vector<std::string>* trace) const {
    const auto& K = db_.calib;
    const bool rt = sc.rayTracing && g.rtFactor.has_value();
    const double obs = rt ? gpu.fpsRt.at(sc.res) : gpu.fpsRaster.at(sc.res);
    const double raw = gpuRawSuiteFps(gpu, sc.res, rt);
    const double gameF = g.gpuFactor * (rt ? *g.rtFactor : 1.0);
    const double q = K.get(K.quality, std::string(toString(sc.quality)), 1.0);
    const double up = K.get(K.upscaling, std::string(toString(sc.upscaling)), 1.0);

    double vram = 1.0;
    bool shortVram = false;
    if (!g.vramInSuite) {
        double need = g.vramNeedGb[static_cast<size_t>(sc.res)] + (rt ? g.rtVramExtraGb : 0.0);
        if (sc.quality == Quality::High) need *= 0.9;
        if (sc.quality == Quality::Medium) need *= 0.8;
        if (sc.upscaling != Upscaling::Off) need *= 0.9;
        if (need > 0 && gpu.vramGb < need) {
            shortVram = true;
            vram = gpu.vramGb / need < K.vramSevereRatio ? K.vramSevere : K.vramShort;
            if (rt && sc.res == Resolution::R4K && gpu.vramGb <= 8) vram = std::min(vram, K.vramRt8gb4k);
        }
    }
    if (vramShort) *vramShort = shortVram;

    double pcie = 1.0;
    std::string pcieNote;
    if (rb.board || rb.cpu) {
        int gen = gpu.pcieGen;
        if (rb.board) gen = std::min(gen, rb.board->pcieX16Gen);
        if (rb.cpu) gen = std::min(gen, rb.cpu->pcieGen);
        const int lanes = std::min(gpu.pcieLanes, rb.cpu ? rb.cpu->gpuLanes : 16);
        if (lanes <= 8 && gen <= 3) pcie = K.pcieX8Gen3;
        else if (lanes <= 8 && gen == 4 && gpu.pcieGen >= 5) pcie = K.pcieX8Gen4;
        else if (lanes >= 16 && gen <= 3) pcie = K.pcieX16Gen3;
        if (pcie < 1.0) pcieNote = std::format(" x PCIe {}.0 x{} link {}", gen, lanes, f2(pcie));
    }
    const double fps = raw * gameF * q * up * vram * pcie;
    if (trace) {
        trace->push_back(std::format("GPU-limited: suite {} fps ({}, {} {}, measured with the reference CPU) -> "
                                     "{} fps with the CPU limit removed",
                                     f1(obs), gpu.model, toString(sc.res), rt ? "ray tracing" : "raster", f1(raw)));
        trace->push_back(std::format("  x game {} ({}) x quality {} {} x upscaling {} {}{}{} = {} fps", f2(gameF),
                                     g.name, toString(sc.quality), f2(q), toString(sc.upscaling), f2(up),
                                     shortVram ? std::format(" x VRAM short ({} GB) {}", gpu.vramGb, f2(vram)) : "",
                                     pcieNote, f1(fps)));
    }
    return fps;
}

GameResult Simulator::gameFps(const ResolvedBuild& rb, const MemoryConfig& mem, const Game& g, const Scenario& sc,
                              double mtThrottle) const {
    const auto& K = db_.calib;
    GameResult r;
    r.gameId = g.id;
    r.name = g.name;
    if (!rb.cpu) return r;
    r.cpuFps = cpuLimitedFps(*rb.cpu, mem, g, sc, &r.trace);
    if (mtThrottle < 0.999) {
        const double t = std::min(1.0, 0.6 + 0.4 * mtThrottle);
        r.cpuFps *= t;
        r.trace.push_back(std::format("  x cooling-limited clocks {} = {} fps", f2(t), f1(r.cpuFps)));
    }
    DQ gpuDq = DQ::Verified;
    if (rb.gpu) {
        r.gpuFps = gpuLimitedFps(*rb.gpu, rb, g, sc, &r.vramShort, &r.trace);
        if (rb.gpu->isEstimated("fps_raster") || (sc.rayTracing && rb.gpu->isEstimated("fps_rt")))
            gpuDq = DQ::Estimate;
    } else if (rb.cpu->igpu) {
        // integrated graphics: rough fixed estimate (Radeon 780M ~30 fps suite 1080p)
        double base = rb.cpu->family == "zen4apu" ? (rb.cpu->id.find("8700g") != std::string::npos ? 30 : 24) : 10;
        const double resF[3] = {1.0, 0.65, 0.38};
        r.gpuFps = base * resF[static_cast<size_t>(sc.res)] * g.gpuFactor *
                   K.get(K.quality, std::string(toString(sc.quality)), 1.0) *
                   K.get(K.upscaling, std::string(toString(sc.upscaling)), 1.0);
        gpuDq = DQ::Estimate;
        r.trace.push_back(std::format("GPU-limited: integrated graphics estimate {} fps", f1(r.gpuFps)));
    } else {
        r.trace.push_back("No graphics: the CPU has no iGPU and no GPU is selected");
        return r;
    }
    r.fps = softmin(r.cpuFps, r.gpuFps);
    r.gpuUtilization = clamp01(r.fps / r.gpuFps);
    if (r.cpuFps < r.gpuFps * 0.9) r.limiter = "CPU";
    else if (r.gpuFps < r.cpuFps * 0.9) r.limiter = "GPU";
    else r.limiter = "Balanced";
    r.headroomPct = (std::max(r.cpuFps, r.gpuFps) / std::min(r.cpuFps, r.gpuFps) - 1.0) * 100.0;
    r.trace.push_back(std::format("Result: soft-min({}, {}; p={}) = {} fps, {}", f1(r.cpuFps), f1(r.gpuFps),
                                  K.softminP, f1(r.fps),
                                  r.limiter == "Balanced" ? std::string("CPU and GPU balanced")
                                                          : r.limiter + "-limited"));

    double low = rb.cpu->x3d ? K.lowX3d : K.lowBase;
    if (mem.singleChannel) low += K.lowSingleChannel;
    if (r.vramShort) low += K.lowVramShort;
    if (mem.totalGb > 0 && mem.totalGb <= 16) low += K.lowRam16;
    if (r.limiter == "GPU") low += K.lowGpuBoundBonus;
    r.low1 = r.fps * std::clamp(low, 0.3, 0.95);

    int fg = 1;
    if (rb.gpu && sc.frameGen > 1) fg = std::min(sc.frameGen, rb.gpu->frameGenMax);
    r.displayedFps = fg > 1 ? r.fps * fg * K.frameGenEfficiency : r.fps;
    if (fg > 1) {
        r.frameGenLatencyMs = K.get(K.frameGenLatencyMs, std::to_string(fg), 10.0);
        r.trace.push_back(std::format("Frame generation {}x: {} displayed fps (rendered {}), about +{} ms latency",
                                      fg, f1(r.displayedFps), f1(r.fps), r.frameGenLatencyMs));
    }

    const DQ side = r.limiter == "CPU" ? rb.cpu->dq : (r.limiter == "GPU" ? gpuDq : worse(rb.cpu->dq, gpuDq));
    r.confidence = worse(side == DQ::Unverified ? DQ::Estimate : side, g.dq);
    if (r.limiter != "GPU" && rb.cpu->isEstimated("gaming_index")) r.confidence = worse(r.confidence, DQ::Estimate);
    const double spread = K.get(K.confidenceSpread, std::string(toString(r.confidence)), 0.12);
    r.fpsLo = r.fps * (1 - spread);
    r.fpsHi = r.fps * (1 + spread);
    return r;
}

// --------------------------------------------------------------- power ---

double Simulator::psuMinimum(const ResolvedBuild& rb, double* peakOut) const {
    const auto& R = db_.rules;
    double extras = static_cast<double>(rb.storage.size()) * R.perDriveW;
    int fans = (rb.pcCase ? rb.pcCase->fansIncluded : 0) + rb.extraFans + (rb.cooler ? rb.cooler->fans : 0);
    extras += fans * R.perFanW + (rb.cooler && rb.cooler->isAio() ? R.aioPumpW : 0.0);
    const double peak = (rb.gpu ? rb.gpu->tgpW : 0.0) + (rb.cpu ? rb.cpu->maxPowerW : 0.0) + R.platformBaseW + extras;
    if (peakOut) *peakOut = peak;
    return std::max(rb.gpu ? rb.gpu->psuRecW : 0.0, roundUp(peak * R.psuHeadroomFactor, R.psuRoundToW));
}

PowerResult Simulator::power(const ResolvedBuild& rb, const Scenario& sc, double gpuUtil) const {
    const auto& K = db_.calib;
    const auto& R = db_.rules;
    PowerResult p;
    p.psuMinW = psuMinimum(rb, &p.peakW);
    const double extras = p.peakW - (rb.gpu ? rb.gpu->tgpW : 0.0) - (rb.cpu ? rb.cpu->maxPowerW : 0.0);
    const double cpuW = rb.cpu ? rb.cpu->gamingPowerW : 0.0;
    const double gpuW = rb.gpu ? std::max(K.gpuIdleW, rb.gpu->tgpW * K.gpuGamingPowerFraction * std::max(0.5, gpuUtil))
                               : 0.0;
    p.gamingW = cpuW + gpuW + extras;
    p.trace.push_back(std::format("Peak: GPU TGP {} W + CPU max {} W + platform/drives/fans {} W = {} W",
                                  rb.gpu ? rb.gpu->tgpW : 0.0, rb.cpu ? rb.cpu->maxPowerW : 0.0, f1(extras),
                                  f1(p.peakW)));
    p.trace.push_back(std::format("PSU minimum: max(GPU vendor {} W, roundUp({} W x {} to {} W)) = {} W",
                                  rb.gpu ? rb.gpu->psuRecW : 0.0, f1(p.peakW), R.psuHeadroomFactor, R.psuRoundToW,
                                  p.psuMinW));
    p.trace.push_back(std::format("Gaming: CPU {} W + GPU {} W ({}% of TGP at {}% utilisation) + {} W = {} W",
                                  f1(cpuW), f1(gpuW), static_cast<int>(K.gpuGamingPowerFraction * 100),
                                  static_cast<int>(gpuUtil * 100), f1(extras), f1(p.gamingW)));
    if (rb.psu) {
        p.psuW = rb.psu->wattageW;
        p.gamingLoad = p.gamingW / p.psuW;
        p.peakLoad = p.peakW / p.psuW;
        double eff = K.get(K.efficiency50, rb.psu->efficiency, K.get(K.efficiency50, "", 0.87));
        if (p.gamingLoad < 0.2) eff -= K.efficiencyLowLoadPenalty;
        if (p.gamingLoad > 0.8) eff -= 0.02;
        p.wallGamingW = p.gamingW / eff;
        p.yearlyKwh = p.wallGamingW * sc.hoursPerDay * 365.0 / 1000.0;
        p.yearlyCostUsd = p.yearlyKwh * sc.usdPerKwh;
        p.trace.push_back(std::format("PSU {} W: gaming load {}%, peak load {}%; {} efficiency ~{}% -> {} W at the wall",
                                      rb.psu->wattageW, static_cast<int>(p.gamingLoad * 100),
                                      static_cast<int>(p.peakLoad * 100), rb.psu->efficiency,
                                      static_cast<int>(eff * 100), f1(p.wallGamingW)));
        p.trace.push_back(std::format("Energy: {} W x {} h/day x 365 = {} kWh/yr x ${}/kWh = ${}/yr",
                                      f1(p.wallGamingW), sc.hoursPerDay, f1(p.yearlyKwh), sc.usdPerKwh,
                                      f2(p.yearlyCostUsd)));
    }
    return p;
}

// ------------------------------------------------------------- thermal ---

double Simulator::coolerRth(const ResolvedBuild& rb, std::string* name) const {
    if (rb.cooler) {
        if (name) *name = rb.cooler->displayName();
        return rb.cooler->rth;
    }
    if (rb.boxCooler) {
        if (name) *name = rb.boxCooler->name + " (bundled)";
        return rb.boxCooler->rth;
    }
    if (name) *name = "none";
    return 0;
}

ThermalResult Simulator::thermal(const ResolvedBuild& rb, const Scenario& sc, double gamingCpuW,
                                 double gamingGpuW) const {
    const auto& K = db_.calib;
    ThermalResult t;
    if (!rb.cpu) return t;
    t.rth = coolerRth(rb, &t.coolerName);
    const double rth = t.rth > 0 ? t.rth : 2.0;  // no cooler at all: effectively uncooled
    const int airflow = rb.pcCase ? rb.pcCase->airflow : 3;
    double risePerW = K.get(K.caseRisePerW, std::to_string(airflow), 0.012);
    const double fanRelief = std::max(0.6, 1.0 - 0.05 * rb.extraFans);
    risePerW *= fanRelief;
    const Cpu& c = *rb.cpu;
    const double k = c.thermalK;
    const double gpuIdle = rb.gpu ? K.gpuIdleW : 0.0;
    const double riseLoad = risePerW * (c.maxPowerW + gpuIdle);
    const double riseGame = risePerW * (gamingCpuW + gamingGpuW);
    t.caseRiseC = riseGame;
    t.cpuTempGamingC = sc.ambientC + riseGame + gamingCpuW * rth * k;
    double tLoad = sc.ambientC + riseLoad + c.maxPowerW * rth * k;
    t.sustainedPowerW = c.maxPowerW;
    t.trace.push_back(std::format("Cooler: {} (R_th {} degC/W), CPU heat-density factor k = {}", t.coolerName,
                                  f2(rth), f2(k)));
    t.trace.push_back(std::format("Full load: {} degC ambient + case rise {} + {} W x {} x {} = {} degC (Tjmax {})",
                                  sc.ambientC, f1(riseLoad), c.maxPowerW, f2(rth), f2(k), f1(tLoad), c.tjmaxC));
    if (tLoad >= c.tjmaxC) {
        t.throttles = true;
        t.sustainedPowerW = std::max(0.0, (c.tjmaxC - sc.ambientC - riseLoad) / (rth * k));
        t.mtPerfFactor = std::pow(std::max(t.sustainedPowerW, 1.0) / c.maxPowerW, K.perfPowerExp);
        tLoad = c.tjmaxC;
        t.trace.push_back(std::format("Throttles: sustains {} W of {} W -> about {}% multithread performance",
                                      f1(t.sustainedPowerW), c.maxPowerW, static_cast<int>(t.mtPerfFactor * 100)));
    }
    t.cpuTempLoadC = tLoad;
    t.trace.push_back(std::format("Gaming: {} + case rise {} + {} W x {} x {} = {} degC", sc.ambientC, f1(riseGame),
                                  f1(gamingCpuW), f2(rth), f2(k), f1(t.cpuTempGamingC)));
    if (rb.gpu) {
        const double delta = K.gpuDeltaTC + (rb.gpu->tgpW - 250.0) / 50.0;
        t.gpuTempC = sc.ambientC + riseGame + delta;
        t.gpuHot = t.gpuTempC > K.gpuHotC;
        t.trace.push_back(std::format("GPU: {} + case rise {} + cooler delta {} = {} degC{}", sc.ambientC,
                                      f1(riseGame), f1(delta), f1(t.gpuTempC), t.gpuHot ? " (hot)" : ""));
    }
    return t;
}

// --------------------------------------------------------------- noise ---

NoiseResult Simulator::noise(const ResolvedBuild& rb, const ThermalResult& th) const {
    const auto& K = db_.calib;
    NoiseResult n;
    double sum = 0;
    auto add = [&](double dba, const std::string& what) {
        if (dba <= 0) return;
        sum += std::pow(10.0, dba / 10.0);
        n.trace.push_back(std::format("{}: {} dBA", what, f1(dba)));
    };
    const int caseFans = (rb.pcCase ? rb.pcCase->fansIncluded : 0) + rb.extraFans;
    for (int i = 0; i < caseFans; ++i) add(K.caseFanDba, std::format("Case fan {}", i + 1));
    if (rb.cooler) {
        double c = rb.cooler->noiseDba > 0 ? rb.cooler->noiseDba : (rb.cooler->type == "passive" ? 0 : 36);
        c -= th.cpuTempGamingC < 70 ? 6.0 : 2.0;  // gaming load: fans below full speed
        add(c, rb.cooler->displayName());
        if (rb.cooler->isAio()) add(25, "AIO pump");
    } else if (rb.boxCooler) {
        add(rb.boxCooler->noiseDba + (th.throttles ? 2 : 0), rb.boxCooler->name);
    }
    if (rb.gpu) add(K.gpuNoiseBaseDba + K.gpuNoisePer100W * rb.gpu->tgpW / 100.0, rb.gpu->model + " fans");
    n.dba = sum > 0 ? 10.0 * std::log10(sum) : 0;
    n.label = n.dba < K.noiseQuiet ? "Quiet" : (n.dba < K.noiseAverage ? "Average" : "Loud");
    n.trace.push_back(std::format("Total under gaming load (logarithmic sum): {} dBA -> {}", f1(n.dba), n.label));
    return n;
}

// ------------------------------------------------------------- storage ---

StorageResult Simulator::storageModel(const ResolvedBuild& rb, const Scenario& sc) const {
    const auto& K = db_.calib;
    StorageResult s;
    for (auto* d : rb.storage) s.totalGb += d->capacityGb;
    if (rb.storage.empty()) {
        s.bootClass = "No drive";
        s.libraryFits = false;
        return s;
    }
    const Storage* os = rb.storage.front();
    std::string itf = os->interface;
    if (itf == "pcie5" && rb.board && rb.board->m2Gen5 == 0) {
        itf = "pcie4";
        s.trace.push_back("The board has no PCIe 5.0 M.2 slot: the Gen5 drive runs at PCIe 4.0 speed");
    }
    s.loadMultiplier = K.get(K.storageLoadMultiplier, itf, 1.0);
    s.bootClass = itf == "hdd" ? "Slow (hard drive)" : (itf == "sata" ? "Good (SATA SSD)" : "Fast (NVMe SSD)");
    const double usable = s.totalGb - 150.0;
    s.libraryFits = usable >= sc.libraryGb;
    s.trace.push_back(std::format("Game load time x{} vs a PCIe 4.0 NVMe drive ({} as OS/game drive)",
                                  f2(s.loadMultiplier), os->displayName()));
    s.trace.push_back(std::format("Capacity {} GB, about {} GB free after the OS for a {} GB game library", s.totalGb,
                                  static_cast<int>(usable), sc.libraryGb));
    return s;
}

// ---------------------------------------------------------------- cost ---

CostResult Simulator::cost(const Build& b, const ResolvedBuild& rb, const Scenario& sc) const {
    CostResult c;
    c.monthsAhead = std::max(0, sc.priceMonthsAhead);
    for (auto [cat, p] : partsOf(rb)) {
        const double usd = projectedPrice(db_, cat, *p, c.monthsAhead);
        CostLine l{cat, p->id, p->displayName(),
                   c.monthsAhead > 0 ? addMonthsIso(p->price.asOf, c.monthsAhead) + " (projected)" : p->price.asOf, usd,
                   p->msrpUsd, 0};
        if (p->msrpUsd > 0) l.vsMsrp = usd / p->msrpUsd;
        c.todayUsd += p->price.usd;
        c.totalUsd += l.usd;
        c.byCategory[std::string(toString(cat))] += l.usd;
        c.lines.push_back(l);
    }
    if (b.budgetUsd > 0) c.overBudgetUsd = c.totalUsd - b.budgetUsd;
    return c;
}

// --------------------------------------------------------------- scores ---

void Simulator::score(const ResolvedBuild& rb, const Scenario& sc, SimResult& r) const {
    const auto& K = db_.calib;
    auto fpsScore = [&](double fps) {
        if (fps <= 0) return 0.0;
        return clamp100(100.0 * std::log(fps / K.fpsFloor) / std::log(K.fpsCeiling / K.fpsFloor));
    };
    Scores& s = r.scores;
    for (int i = 0; i < 3; ++i) s.gaming[i] = fpsScore(r.suiteFpsByRes[i]);
    s.gamingScenario = fpsScore(r.suite.fps);
    s.workstation = clamp100(100.0 * r.workstation.mtScore / K.mtRef);
    if (r.cost.totalUsd > 0) {
        if (sc.workload == Workload::Rendering)
            s.value = clamp100(100.0 * (r.workstation.mtScore / (r.cost.totalUsd / 1000.0)) / 800.0);
        else
            s.value = clamp100(100.0 * (r.suite.fps / (r.cost.totalUsd / 1000.0)) / K.fpsPerKusdRef);
    }
    if (r.power.gamingW > 0) s.efficiency = clamp100(100.0 * (r.suite.fps / r.power.gamingW) / K.fpsPerWRef);
    s.thermals = clamp100(100.0 - std::max(0.0, r.thermal.cpuTempLoadC - 80.0) * 2.5 -
                          std::max(0.0, r.noise.dba - 35.0) * 3.0 - (r.thermal.throttles ? 15.0 : 0.0) -
                          (r.thermal.gpuHot ? 10.0 : 0.0));
    double up = 0;
    if (rb.cpu) up += K.get(K.socketLongevity, rb.cpu->socket, 0);
    if (rb.board) {
        if (rb.moduleCount() < rb.board->dimmSlots) up += 15;
        if (rb.m2Count() < rb.board->m2Slots) up += 15;
        if (rb.board->pcieX16Gen >= 5) up += 10;
    }
    if (rb.psu && r.power.psuMinW > 0) {
        if (rb.psu->wattageW >= r.power.psuMinW * 1.15) up += 20;
        else if (rb.psu->wattageW >= r.power.psuMinW) up += 10;
    }
    if (rb.pcCase && rb.pcCase->airflow >= 4) up += 10;
    s.upgradeability = clamp100(up);
    switch (sc.workload) {
    case Workload::Gaming:
        s.overall = 0.5 * s.gamingScenario + 0.15 * s.value + 0.1 * s.efficiency + 0.15 * s.thermals +
                    0.1 * s.upgradeability;
        break;
    case Workload::Rendering:
        s.overall = 0.5 * s.workstation + 0.15 * s.value + 0.1 * s.efficiency + 0.15 * s.thermals +
                    0.1 * s.upgradeability;
        break;
    case Workload::Mixed:
        s.overall = 0.3 * s.gamingScenario + 0.25 * s.workstation + 0.15 * s.value + 0.05 * s.efficiency +
                    0.15 * s.thermals + 0.1 * s.upgradeability;
        break;
    }
    const double tierBasis = sc.workload == Workload::Rendering ? s.workstation : s.gaming[1];
    s.tier = "Enthusiast";
    for (const auto& [limit, name] : K.tiers)
        if (tierBasis < limit) {
            s.tier = name;
            break;
        }
    s.targetResolution = "Below 60 fps at 1080p Ultra: lower settings or use upscaling";
    for (int i = 2; i >= 0; --i)
        if (r.suiteFpsByRes[i] >= 100) {
            s.targetResolution = std::format("Best at {} high refresh", toString(kAllResolutions[i]));
            break;
        } else if (r.suiteFpsByRes[i] >= 60 && (i == 0 || r.suiteFpsByRes[i - 1] < 100)) {
            s.targetResolution = std::format("Best at {} (60+ fps)", toString(kAllResolutions[i]));
            break;
        }
}

// ----------------------------------------------------------------- run ---

SimResult Simulator::run(const Build& b, const Scenario& sc) const {
    SimResult r;
    const ResolvedBuild rb = resolve(b, db_);
    if (!rb.cpu) r.missing.push_back("CPU");
    if (!rb.board) r.missing.push_back("Motherboard");
    if (rb.memory.empty()) r.missing.push_back("Memory");
    if (rb.storage.empty()) r.missing.push_back("Storage");
    if (!rb.psu) r.missing.push_back("PSU");
    if (!rb.pcCase) r.missing.push_back("Case");
    if (!rb.cooler && !rb.boxCooler) r.missing.push_back("CPU cooler");
    if (!rb.gpu && rb.cpu && !rb.cpu->igpu) r.missing.push_back("GPU");
    for (const auto& id : rb.unknownIds) r.missing.push_back("part not in catalog: " + id);
    r.complete = r.missing.empty();

    r.memory = memoryConfig(rb, db_);
    MemoryConfig mem = r.memory;
    if (mem.effectiveMts == 0) {  // no memory chosen yet: assume the reference kit
        mem.effectiveMts = static_cast<int>(db_.calib.referenceMemMts);
        mem.cas = static_cast<int>(db_.calib.referenceMemCas);
        mem.latencyNs = mem.cas * 2000.0 / mem.effectiveMts;
        mem.modules = 2;
        mem.totalGb = 32;
    }

    r.cost = cost(b, rb, sc);
    r.storage = storageModel(rb, sc);
    if (!rb.cpu) return r;

    // first pass: suite at scenario settings to estimate gaming power for the thermal model
    const Game& suite = *db_.game("suite");
    GameResult pre = gameFps(rb, mem, suite, sc);
    const double cpuGameW = rb.cpu->gamingPowerW;
    const double gpuGameW =
        rb.gpu ? std::max(db_.calib.gpuIdleW, rb.gpu->tgpW * db_.calib.gpuGamingPowerFraction *
                                                   std::max(0.5, pre.gpuUtilization))
               : 0.0;
    r.thermal = thermal(rb, sc, cpuGameW, gpuGameW);
    const double throttle = r.thermal.mtPerfFactor;

    r.suite = gameFps(rb, mem, suite, sc, throttle);
    for (int i = 0; i < 3; ++i) {
        Scenario s2 = sc;
        s2.res = kAllResolutions[i];
        r.suiteFpsByRes[i] = gameFps(rb, mem, suite, s2, throttle).fps;
    }
    r.games.push_back(r.suite);
    for (const auto& g : db_.games) {
        if (g.id == "suite") continue;
        if (!sc.games.empty() && std::find(sc.games.begin(), sc.games.end(), g.id) == sc.games.end()) continue;
        r.games.push_back(gameFps(rb, mem, g, sc, throttle));
    }

    r.power = power(rb, sc, r.suite.gpuUtilization);
    r.noise = noise(rb, r.thermal);
    r.workstation.mtScore = rb.cpu->mtScore * throttle;
    r.workstation.stScore = rb.cpu->stScore;
    if (const Cpu* ref = db_.cpu(db_.calib.referenceCpu))
        r.workstation.renderTimeRel = r.workstation.mtScore > 0 ? ref->mtScore / r.workstation.mtScore : 0;
    if (r.suite.fps > 0) r.cost.usdPerFps = r.cost.totalUsd / r.suite.fps;
    if (r.workstation.mtScore > 0) r.cost.usdPerMtPoint = r.cost.totalUsd / r.workstation.mtScore;
    score(rb, sc, r);
    return r;
}

}  // namespace ssembl

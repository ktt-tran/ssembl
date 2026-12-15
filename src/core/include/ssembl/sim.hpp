// ssembl core: simulation models (plan section 6, formulas in docs/models.md).
// Every model returns its value together with an explanation trace.
#pragma once

#include <map>
#include <string>
#include <vector>

#include "ssembl/build.hpp"

namespace ssembl {

enum class Quality { Medium, High, Ultra };
enum class Upscaling { Off, Quality, Balanced, Performance };
enum class Workload { Gaming, Rendering, Mixed };

std::string_view toString(Quality q);
std::string_view toString(Upscaling u);
std::string_view toString(Workload w);
std::optional<Quality> qualityFromString(std::string_view s);
std::optional<Upscaling> upscalingFromString(std::string_view s);
std::optional<Workload> workloadFromString(std::string_view s);

/// What the user wants to simulate (PRD FR-PERF-1, FR-PHY-6, FR-PHY-2).
struct Scenario {
    Resolution res = Resolution::R1440p;
    Quality quality = Quality::Ultra;
    bool rayTracing = false;
    Upscaling upscaling = Upscaling::Off;
    int frameGen = 1;                ///< 1 = off, 2, 3, 4, 6 (capped by the GPU)
    std::vector<std::string> games;  ///< empty = every game in games.json
    double ambientC = 22;
    double usdPerKwh = 0.17;
    double hoursPerDay = 3;
    double libraryGb = 500;
    Workload workload = Workload::Gaming;
    int priceMonthsAhead = 0;        ///< > 0: price parts as projected by the market trend (FR-COST-4)
};

/// Effective memory configuration (CMP-05).
struct MemoryConfig {
    int totalGb = 0, modules = 0, effectiveMts = 0, cas = 0;
    bool singleChannel = false, twoDpc = false, mixedKits = false, profileAvailable = true;
    double latencyNs = 0;
};
MemoryConfig memoryConfig(const ResolvedBuild& rb, const Database& db);

struct GameResult {
    std::string gameId, name;
    double cpuFps = 0, gpuFps = 0;  ///< CPU-limited and GPU-limited rendered fps
    double fps = 0;                 ///< rendered average fps (soft-min)
    double fpsLo = 0, fpsHi = 0;    ///< confidence range
    double low1 = 0;                ///< 1% low
    double displayedFps = 0;        ///< with frame generation (== fps when off)
    double frameGenLatencyMs = 0;
    std::string limiter;            ///< "CPU", "GPU" or "Balanced"
    double gpuUtilization = 0;      ///< 0..1 estimate
    double headroomPct = 0;         ///< how much faster the non-limiting side is
    bool vramShort = false;
    DQ confidence = DQ::Verified;
    std::vector<std::string> trace;
};

struct PowerResult {
    double gamingW = 0, peakW = 0, psuMinW = 0, psuW = 0;
    double gamingLoad = 0, peakLoad = 0;  ///< fraction of PSU rating
    double wallGamingW = 0, yearlyKwh = 0, yearlyCostUsd = 0;
    std::vector<std::string> trace;
};

struct ThermalResult {
    std::string coolerName;
    double rth = 0, caseRiseC = 0;
    double cpuTempLoadC = 0, cpuTempGamingC = 0;
    double sustainedPowerW = 0;  ///< full-load power the cooler can hold below Tjmax
    double mtPerfFactor = 1;     ///< multithread performance kept (1 = no throttle)
    bool throttles = false;
    double gpuTempC = 0;
    bool gpuHot = false;
    std::vector<std::string> trace;
};

struct NoiseResult {
    double dba = 0;
    std::string label;  ///< Quiet / Average / Loud
    std::vector<std::string> trace;
};

struct StorageResult {
    double loadMultiplier = 1;  ///< game load time vs a PCIe 4.0 NVMe drive
    std::string bootClass;
    int totalGb = 0;
    bool libraryFits = true;
    std::vector<std::string> trace;
};

struct CostLine {
    Category category;
    std::string id, name, asOf;
    double usd = 0, msrp = 0;
    double vsMsrp = 0;  ///< street / MSRP, 0 when MSRP unknown
};

struct CostResult {
    double totalUsd = 0;
    std::vector<CostLine> lines;
    std::map<std::string, double> byCategory;
    double usdPerFps = 0, usdPerMtPoint = 0;
    double overBudgetUsd = 0;  ///< positive when over budget
    int monthsAhead = 0;       ///< > 0 when prices are market-trend projections
    double todayUsd = 0;       ///< total at today's prices
};

struct WorkstationResult {
    double mtScore = 0, stScore = 0;  ///< Cinebench 2024 style, after throttling
    double renderTimeRel = 1;         ///< render time relative to the reference CPU
};

struct Scores {
    double gaming[3]{};  ///< per resolution
    double gamingScenario = 0, workstation = 0, value = 0, efficiency = 0, thermals = 0, upgradeability = 0;
    double overall = 0;
    std::string tier, targetResolution;
};

struct SimResult {
    bool complete = false;
    std::vector<std::string> missing;  ///< empty slots that stop a full simulation
    MemoryConfig memory;
    std::vector<GameResult> games;     ///< scenario games (suite average first)
    GameResult suite;                  ///< suite average at the scenario settings
    double suiteFpsByRes[3]{};         ///< suite average at each resolution (scenario settings otherwise)
    PowerResult power;
    ThermalResult thermal;
    NoiseResult noise;
    StorageResult storage;
    CostResult cost;
    WorkstationResult workstation;
    Scores scores;
};

class Simulator {
public:
    explicit Simulator(const Database& db) : db_(db) {}

    SimResult run(const Build& b, const Scenario& sc) const;

    // Individual models (public for tests and the advisor).
    GameResult gameFps(const ResolvedBuild& rb, const MemoryConfig& mem, const Game& g, const Scenario& sc,
                       double mtThrottle = 1.0) const;
    double cpuLimitedFps(const Cpu& cpu, const MemoryConfig& mem, const Game& g, const Scenario& sc,
                         std::vector<std::string>* trace = nullptr) const;
    double gpuLimitedFps(const Gpu& gpu, const ResolvedBuild& rb, const Game& g, const Scenario& sc,
                         bool* vramShort = nullptr, std::vector<std::string>* trace = nullptr) const;
    /// Suite fps for a GPU with the reference CPU removed (inverse soft-min).
    double gpuRawSuiteFps(const Gpu& gpu, Resolution res, bool rt) const;
    PowerResult power(const ResolvedBuild& rb, const Scenario& sc, double gpuUtil) const;
    ThermalResult thermal(const ResolvedBuild& rb, const Scenario& sc, double gamingCpuW, double gamingGpuW) const;
    NoiseResult noise(const ResolvedBuild& rb, const ThermalResult& th) const;
    StorageResult storageModel(const ResolvedBuild& rb, const Scenario& sc) const;
    CostResult cost(const Build& b, const ResolvedBuild& rb, const Scenario& sc = {}) const;
    /// Minimum PSU wattage: max(GPU vendor rec, roundUp(peak * headroom)).
    double psuMinimum(const ResolvedBuild& rb, double* peakW = nullptr) const;
    /// Effective cooler thermal resistance (selected cooler or bundled box cooler), 0 if none.
    double coolerRth(const ResolvedBuild& rb, std::string* name = nullptr) const;

    double softmin(double a, double b) const;

private:
    void score(const ResolvedBuild& rb, const Scenario& sc, SimResult& r) const;
    const Database& db_;
};

}  // namespace ssembl

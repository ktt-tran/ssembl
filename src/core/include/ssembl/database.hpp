// ssembl core: catalog, games, rule thresholds and model constants loaded from data/.
#pragma once

#include <filesystem>
#include <functional>
#include <map>
#include <stdexcept>
#include <string>
#include <vector>

#include "ssembl/types.hpp"

namespace ssembl {

/// Raised when a data file is missing or invalid (NFR-8: refuse to load and say why).
class DataError : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

/// Thresholds for the rule engine (data/rules.json).
struct Rules {
    double coolerHeightMarginMm = 3, coolerHeightWarnMarginMm = 5, frontRadiatorThicknessMm = 30;
    double psuHeadroomFactor = 1.25, psuRoundToW = 50, psuLoadWarn = 0.80, psuLoadError = 1.0;
    double platformBaseW = 75, perDriveW = 8, perFanW = 3, aioPumpW = 5;
    int twoDpcMaxMts = 5600;
    int gpu8pinAdapterMinPcie8 = 3;
    double highPowerCpuW = 200, defaultRamClearanceMm = 45, lowProfileRamMm = 35;
};

struct BoxCooler {
    std::string id, name;
    double rth = 0.6, heightMm = 60, noiseDba = 38;
    int fans = 1;
};

/// Model constants (data/calibration.json); see docs/models.md.
struct Calibration {
    double softminP = 5;
    std::string referenceCpu = "amd-ryzen-7-9800x3d";
    double referenceMemMts = 6000, referenceMemCas = 30;
    std::map<std::string, double> quality, qualityCpu, upscaling, efficiency50, caseRisePerW,
        storageLoadMultiplier, socketLongevity, confidenceSpread, frameGenLatencyMs;
    double upscalingCpuCost = 0.98, frameGenEfficiency = 0.9, rtCpuFactor = 0.9;
    double vramShort = 0.7, vramSevere = 0.45, vramSevereRatio = 0.7, vramRt8gb4k = 0.35;
    double pcieX8Gen3 = 0.93, pcieX8Gen4 = 0.98, pcieX16Gen3 = 0.98;
    double memSpeedExp = 0.12, memLatencyExp = 0.08, x3dMemSensitivity = 0.5, singleChannelFactor = 0.82;
    double cacheBonusX3d = 0.10, cacheBonusNonX3d = -0.05;
    double lowBase = 0.74, lowX3d = 0.80, lowSingleChannel = -0.08, lowVramShort = -0.15, lowRam16 = -0.03,
           lowGpuBoundBonus = 0.04;
    double gpuGamingPowerFraction = 0.9, gpuIdleW = 20;
    double efficiencyLowLoadPenalty = 0.04;
    double gpuDeltaTC = 45, gpuHotC = 83, ambientC = 22, perfPowerExp = 0.3;
    std::map<std::string, BoxCooler> boxCoolers;
    double caseFanDba = 30, gpuNoiseBaseDba = 30, gpuNoisePer100W = 3;
    double noiseQuiet = 36, noiseAverage = 42;
    double gameLibraryGb = 500;
    double fpsFloor = 30, fpsCeiling = 240, mtRef = 2400, fpsPerKusdRef = 60, fpsPerWRef = 0.4;
    std::vector<std::pair<double, std::string>> tiers;
    double usdPerKwh = 0.17, hoursPerDay = 3;

    double get(const std::map<std::string, double>& m, const std::string& k, double fallback) const {
        auto it = m.find(k);
        return it == m.end() ? fallback : it->second;
    }
};

/// One dated price observation (data/prices/history.json).
struct PricePoint {
    std::string date;  ///< ISO date (YYYY-MM-DD)
    double usd = 0;
    std::string kind = "street";  ///< msrp, street, current, forecast
    std::string source;
};

/// Market-wide price drift for one category.
struct PriceMarket {
    double monthlyPct = 0;           ///< expected change per month, in percent
    std::string outlook = "stable";  ///< rising, falling, stable
    std::string note, source, indexLabel;
    std::vector<std::pair<std::string, double>> index;  ///< dated market index points
};

struct PriceHistoryData {
    std::string asOf;
    std::map<std::string, std::vector<PricePoint>> parts;  ///< by part id, points between MSRP and now
    std::map<Category, PriceMarket> markets;
};

/// Everything the engine needs, loaded once from a data folder.
class Database {
public:
    /// Load from a data folder (the one holding catalog/, games.json, rules.json, calibration.json).
    static Database load(const std::filesystem::path& dataDir);
    /// Search order: explicit path, $SSEMBL_DATA, <exe dir>/data, <exe dir>/../share/ssembl/data,
    /// ./data, then the source-tree data folder compiled in.
    /// Folder of the running executable (/proc/self/exe on Linux, so it works when started from PATH).
    static std::filesystem::path executableDir(const char* argv0);
    static std::filesystem::path findDataDir(const std::filesystem::path& explicitDir = {},
                                             const std::filesystem::path& exeDir = {});

    std::vector<Cpu> cpus;
    std::vector<Gpu> gpus;
    std::vector<Motherboard> motherboards;
    std::vector<MemoryKit> memory;
    std::vector<Storage> storage;
    std::vector<Psu> psus;
    std::vector<Case> cases;
    std::vector<Cooler> coolers;
    std::vector<Chipset> chipsets;
    std::vector<Game> games;
    Rules rules;
    Calibration calib;
    std::string pricesAsOf;
    PriceHistoryData priceHistory;  ///< empty when data/prices/history.json is missing
    std::filesystem::path dataDir;

    const Cpu* cpu(const std::string& id) const;
    const Gpu* gpu(const std::string& id) const;
    const Motherboard* motherboard(const std::string& id) const;
    const MemoryKit* memoryKit(const std::string& id) const;
    const Storage* drive(const std::string& id) const;
    const Psu* psu(const std::string& id) const;
    const Case* pcCase(const std::string& id) const;
    const Cooler* cooler(const std::string& id) const;
    const Chipset* chipset(const std::string& id) const;
    const Game* game(const std::string& id) const;
    /// Any part by id in a category, as its common base.
    const PartBase* part(Category c, const std::string& id) const;
    /// Visit every part of a category.
    void forEach(Category c, const std::function<void(const PartBase&)>& fn) const;
    size_t count(Category c) const;

    /// Cross-file sanity checks; empty when the data is consistent.
    std::vector<std::string> validate() const;
};

}  // namespace ssembl

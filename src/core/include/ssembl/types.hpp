// ssembl core: part types shared by every module.
#pragma once

#include <algorithm>
#include <array>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace ssembl {

/// Data-quality tag carried by every record (PRD FR-CAT-3).
enum class DQ { Verified, Spec, Estimate, Unverified };

std::string_view toString(DQ dq);
DQ dqFromString(std::string_view s);
/// The less trustworthy of two tags.
inline DQ worse(DQ a, DQ b) { return static_cast<int>(a) > static_cast<int>(b) ? a : b; }

enum class Category { Cpu, Gpu, Motherboard, Memory, Storage, Psu, Case, Cooler };
inline constexpr std::array<Category, 8> kAllCategories{Category::Cpu,     Category::Gpu,    Category::Motherboard,
                                                        Category::Memory,  Category::Storage, Category::Psu,
                                                        Category::Case,    Category::Cooler};
std::string_view toString(Category c);
std::string_view pluralLabel(Category c);

enum class Resolution { R1080p = 0, R1440p = 1, R4K = 2 };
inline constexpr std::array<Resolution, 3> kAllResolutions{Resolution::R1080p, Resolution::R1440p, Resolution::R4K};
std::string_view toString(Resolution r);
std::optional<Resolution> resolutionFromString(std::string_view s);

struct Price {
    double usd = 0;
    std::string asOf;   ///< ISO date the price was observed
    std::string source;
};

/// Fields common to every part.
struct PartBase {
    std::string id;
    std::string brand;
    std::string model;
    Price price;
    double msrpUsd = 0;  ///< 0 when unknown
    DQ dq = DQ::Verified;
    std::string dqNote;
    std::vector<std::string> estimatedFields;  ///< fields that are estimates or unverified

    bool isEstimated(std::string_view field) const {
        return std::find(estimatedFields.begin(), estimatedFields.end(), field) != estimatedFields.end();
    }
    /// Model name with the brand prepended unless the model already starts with it.
    std::string displayName() const;
};

struct FpsTable {
    std::array<double, 3> v{};  ///< 1080p, 1440p, 4K
    double at(Resolution r) const { return v[static_cast<size_t>(r)]; }
};

struct Cpu : PartBase {
    std::string arch, socket, family;
    int cores = 0, threads = 0, pCores = 0, eCores = 0;
    double baseGhz = 0, boostGhz = 0, l3Mb = 0;
    double tdpW = 0, maxPowerW = 0, gamingPowerW = 0, loadPowerW = 0;
    bool igpu = false, x3d = false, coolerIncluded = false, cudimm = false;
    std::string boxCooler;  ///< id in calibration box_coolers, when included
    std::vector<std::string> memTypes;
    int memOfficialMts = 5600;
    int pcieGen = 5, gpuLanes = 16;
    double gamingIndex = 0;  ///< 9800X3D = 100 at CPU-bound 1080p
    double stScore = 0, mtScore = 0;  ///< Cinebench 2024 1T / nT
    double thermalK = 1.0;  ///< k_family heat-density multiplier
    double tjmaxC = 95;
    std::vector<std::string> chipsets;
    std::vector<std::string> biosUpdateChipsets;
    std::string biosNote, release;
    int epsRequired = 1;
    bool supportsMem(std::string_view t) const {
        return std::find(memTypes.begin(), memTypes.end(), t) != memTypes.end();
    }
};

struct Gpu : PartBase {
    std::string arch, vramType, upscaler, release;
    bool legacy = false;
    double vramGb = 0, busBits = 0, tgpW = 0, psuRecW = 0;
    int conn12v2x6 = 0, connPcie8 = 0;
    int pcieGen = 5, pcieLanes = 16;
    double lengthMm = 0, slots = 2;
    int frameGenMax = 2;
    FpsTable fpsRaster, fpsRt;
};

struct Chipset {
    std::string id, socket, status;
    bool cpuOc = false, memOc = true, m2Gen5 = false;
    int gpuPcieGen = 4, maxDimmSlots = 4;
};

struct Motherboard : PartBase {
    std::string socket, chipset, formFactor, memType, wifi;
    bool backConnect = false;
    int dimmSlots = 4, maxMemGb = 128, maxMemMts = 6400, m2Slots = 2, m2Gen5 = 0, pcieX16Gen = 4;
    int epsConnectors = 1;
};

struct MemoryKit : PartBase {
    std::string type;
    int capacityGb = 0, modules = 2, moduleGb = 0, speedMts = 0, cas = 0;
    double voltage = 1.35, heightMm = 35;
    bool rgb = false, cudimm = false;
    std::vector<std::string> profiles;
    double latencyNs() const { return speedMts > 0 ? cas * 2000.0 / speedMts : 0; }
};

struct Storage : PartBase {
    std::string interface;   ///< pcie5, pcie4, pcie3, sata, hdd
    std::string formFactor;  ///< m2, 2.5in, 3.5in
    int capacityGb = 0;
    double seqReadMbps = 0, seqWriteMbps = 0, tbw = 0;
    bool dram = false;
    std::string heatsink;
    bool isM2() const { return formFactor == "m2"; }
};

struct Psu : PartBase {
    int wattageW = 0;
    std::string efficiency, cybenetics, modular, formFactor, tier;
    double atxVersion = 3.0;
    int native12v2x6 = 0, pcie8Count = 0, epsCount = 2;
    double lengthMm = 160;
    int warrantyYears = 0;
};

struct Case : PartBase {
    std::string type, notes;
    std::vector<std::string> mbSupport;
    bool backConnect = false;
    double maxGpuMm = 0, maxGpuFrontRadMm = 0, maxCoolerMm = 0;
    int radTopMm = 0, radFrontMm = 0, radSideMm = 0;
    int fansIncluded = 0, airflow = 3, expansionSlots = 7;
    std::vector<std::string> psuTypes;
    double psuMaxMm = 200;
    bool supportsBoard(std::string_view ff) const {
        return std::find(mbSupport.begin(), mbSupport.end(), ff) != mbSupport.end();
    }
    bool supportsPsu(std::string_view ff) const {
        return std::find(psuTypes.begin(), psuTypes.end(), ff) != psuTypes.end();
    }
};

struct Cooler : PartBase {
    std::string type;  ///< air, aio, passive
    double heightMm = 0;
    int radiatorMm = 0;
    double radiatorThicknessMm = 0, pumpHeightMm = 0;
    int fans = 0;
    std::vector<std::string> sockets;
    double rth = 0.35;  ///< thermal resistance in degC/W
    double noiseDba = 0;
    std::optional<double> ramClearanceMm;  ///< empty = unlimited
    std::string notes;
    bool isAio() const { return type == "aio"; }
    bool supportsSocket(std::string_view s) const {
        return std::find(sockets.begin(), sockets.end(), s) != sockets.end();
    }
};

/// A per-game scaling profile (data/games.json).
struct Game {
    std::string id, name;
    double gpuFactor = 1, cpuFpsRef = 200;
    std::array<double, 3> vramNeedGb{};
    double rtVramExtraGb = 0;
    std::optional<double> rtFactor;  ///< empty: game has no RT mode
    double cacheSensitivity = 0.5, memSensitivity = 0.5;
    bool vramInSuite = false;  ///< VRAM effects already inside the suite data
    DQ dq = DQ::Estimate;
};

}  // namespace ssembl

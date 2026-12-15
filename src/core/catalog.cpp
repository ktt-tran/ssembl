#include "ssembl/catalog.hpp"

#include <algorithm>
#include <cctype>
#include <format>

namespace ssembl {

double partScore(const PartBase& p, Category c) {
    switch (c) {
    case Category::Cpu: return static_cast<const Cpu&>(p).gamingIndex;
    case Category::Gpu: return static_cast<const Gpu&>(p).fpsRaster.at(Resolution::R1440p);
    case Category::Psu: return static_cast<const Psu&>(p).wattageW;
    case Category::Memory: return static_cast<const MemoryKit&>(p).capacityGb;
    case Category::Storage: return static_cast<const Storage&>(p).capacityGb;
    case Category::Cooler: return 1.0 / static_cast<const Cooler&>(p).rth;
    case Category::Case: return static_cast<const Case&>(p).maxGpuMm;
    case Category::Motherboard: return static_cast<const Motherboard&>(p).m2Slots;
    }
    return 0;
}

std::string keySpecs(const PartBase& p, Category c) {
    switch (c) {
    case Category::Cpu: {
        auto& x = static_cast<const Cpu&>(p);
        return std::format("{} {}C/{}T {:.1f}GHz idx {:.0f} MT {:.0f} {}W", x.socket, x.cores, x.threads, x.boostGhz,
                           x.gamingIndex, x.mtScore, x.maxPowerW);
    }
    case Category::Gpu: {
        auto& x = static_cast<const Gpu&>(p);
        return std::format("{}GB {}W {}mm 1440p {:.0f}fps RT {:.0f}", x.vramGb, x.tgpW, x.lengthMm,
                           x.fpsRaster.at(Resolution::R1440p), x.fpsRt.at(Resolution::R1440p));
    }
    case Category::Motherboard: {
        auto& x = static_cast<const Motherboard&>(p);
        return std::format("{} {} {} {}xDIMM {}xM.2 PCIe{}", x.socket, x.chipset, x.formFactor, x.dimmSlots, x.m2Slots,
                           x.pcieX16Gen);
    }
    case Category::Memory: {
        auto& x = static_cast<const MemoryKit&>(p);
        return std::format("{}GB {}x{} {}-{} CL{}", x.capacityGb, x.modules, x.moduleGb, x.type, x.speedMts, x.cas);
    }
    case Category::Storage: {
        auto& x = static_cast<const Storage&>(p);
        return std::format("{} {} {}GB {:.0f}MB/s", x.interface, x.formFactor, x.capacityGb, x.seqReadMbps);
    }
    case Category::Psu: {
        auto& x = static_cast<const Psu&>(p);
        return std::format("{}W {} ATX{:.1f} {} 12V-2x6:{}", x.wattageW, x.efficiency, x.atxVersion, x.formFactor,
                           x.native12v2x6);
    }
    case Category::Case: {
        auto& x = static_cast<const Case&>(p);
        return std::format("GPU {:.0f}mm cooler {:.0f}mm airflow {}/5", x.maxGpuMm, x.maxCoolerMm, x.airflow);
    }
    case Category::Cooler: {
        auto& x = static_cast<const Cooler&>(p);
        return x.isAio() ? std::format("AIO {}mm Rth {:.2f}", x.radiatorMm, x.rth)
                         : std::format("{} {:.0f}mm Rth {:.2f}", x.type, x.heightMm, x.rth);
    }
    }
    return "";
}

std::optional<Category> categoryFromString(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
    if (s == "cpu" || s == "cpus") return Category::Cpu;
    if (s == "gpu" || s == "gpus") return Category::Gpu;
    if (s == "motherboard" || s == "motherboards" || s == "board") return Category::Motherboard;
    if (s == "memory" || s == "ram") return Category::Memory;
    if (s == "storage" || s == "ssd" || s == "drive") return Category::Storage;
    if (s == "psu" || s == "psus") return Category::Psu;
    if (s == "case" || s == "cases") return Category::Case;
    if (s == "cooler" || s == "coolers") return Category::Cooler;
    return std::nullopt;
}

std::optional<Category> categoryOf(const Database& db, const std::string& id) {
    for (auto c : kAllCategories)
        if (db.part(c, id)) return c;
    return std::nullopt;
}

}  // namespace ssembl

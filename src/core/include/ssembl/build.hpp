// ssembl core: a user's build (selected part ids) and its .ssembl file format.
#pragma once

#include <filesystem>
#include <string>
#include <vector>

#include "ssembl/database.hpp"

namespace ssembl {

/// A build is a set of part ids; parts are looked up in the Database when needed.
struct Build {
    std::string name = "New build";
    std::string cpu, gpu, motherboard, cooler, psu, pcCase;
    std::vector<std::string> memory;   ///< memory kit ids (each kit may hold several modules)
    std::vector<std::string> storage;  ///< first drive is the OS drive
    int extraFans = 0;                 ///< case fans bought in addition to the case's own
    std::string radiatorPosition = "auto";  ///< auto, top, front, side
    double budgetUsd = 0;              ///< 0 = no budget
    std::string notes;

    bool operator==(const Build&) const = default;
};

/// A build with its parts resolved to catalog records. Pointers are null for
/// empty slots; ids that are not in the catalog are listed in `unknownIds`.
struct ResolvedBuild {
    const Cpu* cpu = nullptr;
    const Gpu* gpu = nullptr;
    const Motherboard* board = nullptr;
    const Cooler* cooler = nullptr;
    const Psu* psu = nullptr;
    const Case* pcCase = nullptr;
    std::vector<const MemoryKit*> memory;
    std::vector<const Storage*> storage;
    const BoxCooler* boxCooler = nullptr;  ///< used when no cooler is selected and the CPU has one
    std::vector<std::string> unknownIds;
    int extraFans = 0;
    std::string radiatorRequest = "auto";

    /// Total memory modules across kits.
    int moduleCount() const;
    int memoryGb() const;
    int m2Count() const;
    /// Effective radiator position for an AIO in this case ("" if not an AIO / nowhere fits).
    std::string radiatorPosition(const std::string& requested) const;
};

ResolvedBuild resolve(const Build& b, const Database& db);

/// Price-relevant part list: (category, part) for every selected part.
std::vector<std::pair<Category, const PartBase*>> partsOf(const ResolvedBuild& rb);

// --- .ssembl files (JSON, schema data/schema/build.schema.json) ---
inline constexpr int kBuildSchemaVersion = 1;
std::string buildsToJson(const std::vector<Build>& builds, int indent = 2);
std::vector<Build> buildsFromJson(const std::string& text);  ///< throws DataError
std::vector<Build> loadBuildFile(const std::filesystem::path& p);
void saveBuildFile(const std::filesystem::path& p, const std::vector<Build>& builds);

/// Starter presets shipped in data/presets/*.ssembl (FR-BLD-4).
std::vector<Build> loadPresets(const Database& db);

}  // namespace ssembl

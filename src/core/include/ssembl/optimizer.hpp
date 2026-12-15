// ssembl core: budget optimizer (FR-ADV-7, US15).
//
// Finds the build that maximizes a target score (gaming at the scenario's settings, rendering or mixed)
// under a budget and user constraints. Two phases:
//  1. Seed: every CPU x GPU x shortlisted case, with the cheapest supporting parts that are compatible
//     and adequate (board, memory, drive, a non-throttling cooler, a PSU that covers the minimum).
//  2. Local search: from the best seeds, try every single-part swap (repairing board, cooler and PSU
//     when a swap needs it) and keep any swap that raises the objective, until no swap helps.
// Every candidate must pass the compatibility rules with no errors and meet every constraint.
#pragma once

#include <map>
#include <string>
#include <vector>

#include "ssembl/build.hpp"
#include "ssembl/sim.hpp"

namespace ssembl {

struct OptimizeInput {
    double budgetUsd = 2000;
    Scenario scenario;  ///< target: workload, resolution, quality, RT, upscaling, games

    // constraints
    std::map<Category, std::string> require;  ///< parts that must be used (memory/storage: the main kit/drive)
    std::vector<std::string> exclude;         ///< part ids that must not be used
    std::string cpuBrand, gpuBrand;           ///< "" = any, else AMD / Intel / NVIDIA
    int minMemoryGb = 0;                      ///< 0 = pick by budget (16 GB under $1,300, else 32 GB)
    int minStorageGb = 0;                     ///< 0 = pick by budget (1 TB under $1,300, else 2 TB)
    double maxNoiseDba = 0;                   ///< 0 = no limit
    double maxPeakPowerW = 0;                 ///< peak system draw, 0 = no limit
    bool smallFormFactor = false;             ///< Mini-ITX boards and cases only
    bool preferQuiet = false;                 ///< soft preference: trade a little score for lower noise
    bool requireGpu = true;                   ///< false allows iGPU-only builds
    int runnersUp = 3;                        ///< alternatives with a different CPU or GPU
};

struct OptimizeCandidate {
    Build build;
    double objective = 0;
    double targetScore = 0;
    double totalUsd = 0;
    double suiteFps = 0;
    double noiseDba = 0;
    double peakW = 0;
};

struct OptimizeResult {
    bool found = false;
    OptimizeCandidate best;
    std::vector<OptimizeCandidate> runnersUp;
    std::vector<std::string> explanation;  ///< why this build, in plain language
    std::vector<std::string> limits;       ///< which constraints bind ("Budget: $1,987 of $2,000 used")
    int evaluated = 0;                     ///< builds simulated
};

/// Objective the optimizer maximizes, exposed for tests and the UI.
double optimizeObjective(const SimResult& r, const OptimizeInput& in);

OptimizeResult optimize(const Database& db, const OptimizeInput& in);

}  // namespace ssembl

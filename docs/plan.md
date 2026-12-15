# ssembl: Build Plan for the C++ PC Build Simulator

_Version 1.0 · 15 Dec 2026 · Repo: [ktt-tran/ssembl](https://github.com/ktt-tran/ssembl) (empty except README at time of writing)_
_Companion docs: [PRD](ssembl_PRD.md) · [Parts datasheet](../research/ssembl_pc_parts_datasheet_dec2026.xlsx) · [Research report](../research/PC%20components%20datasheet%20Dec%202026.md)_

---

## 1. What we are building

**ssembl** is a desktop application, written in modern C++, that lets a user assemble PC builds from a researched parts catalog, checks that every part fits and works together, and simulates how the build performs: estimated FPS per game and resolution, CPU/GPU bottleneck, power draw and PSU headroom, CPU temperature and noise, storage load times, total cost and value. It holds several builds side by side, compares them, and explains in plain language what to change and why.

The product requirements live in the PRD. This document covers **how** we build it: architecture, tech stack, repository layout, data pipeline, simulation engine design, milestones, testing and risks.

## 2. Key decisions (made, with reasons)

| # | Decision | Choice | Why |
|---|---|---|---|
| D1 | Language standard | **C++20** (C++23 features only where GCC 13 / Clang 17 / MSVC 17.8 all support them) | Concepts, ranges, `std::format`, `std::span`, designated initializers; broad compiler support on all three OSes. |
| D2 | Build system | **CMake ≥ 3.25** with presets (`CMakePresets.json`) | Industry standard, works with every IDE and CI. |
| D3 | Dependencies | **vcpkg manifest mode** (`vcpkg.json`), with CMake `FetchContent` fallback for header-only libs | Reproducible, cross-platform, pinned versions. |
| D4 | GUI | **Dear ImGui (docking branch) + GLFW + OpenGL 3.3**, charts with **ImPlot** | Fast to build data-dense tool UIs in pure C++, tiny binary, no licensing friction (Qt is heavier and LGPL/commercial). |
| D5 | CLI | **CLI11** | A headless CLI (`ssembl-cli`) exercises the same core and makes the engine scriptable and testable. |
| D6 | Data format | **JSON catalog files** (one per category) validated by a JSON Schema, parsed with **nlohmann/json** | Human-editable, diffable in git, easy to regenerate from the datasheet. SQLite is unnecessary at a few hundred parts. |
| D7 | Saved builds | JSON `.ssembl` files (build list + settings) | Portable, shareable, versioned schema. |
| D8 | Logging / formatting | **spdlog** + **fmt** (or `std::format`) | Standard, fast. |
| D9 | Tests | **Catch2 v3** unit tests + golden-file regression tests for the models | Model accuracy is the product, so it gets its own test suite. |
| D10 | Architecture | **Core library + thin front ends** (`ssembl_core`, `ssembl-cli`, `ssembl-gui`) | Engine is UI-agnostic, unit-testable, and a later web/WASM or Qt front end can reuse it. |
| D11 | Rules | **Data-driven rule engine** (rules registered in C++, thresholds in `rules.json`) | Thresholds change as research is recalibrated without recompiling. |
| D12 | Models | **Transparent, calibrated analytic models** (not ML) | Explainable to users ("why 92 fps?"), small data set, easy to recalibrate. |
| D13 | Pricing | Prices are **dated snapshots** with an optional market-trend multiplier | Dec 2026 prices are volatile (RAM 4–6×, GPUs 1.3–3.3× MSRP). |
| D14 | Licensing | MIT for code; catalog data credited to sources in `data/SOURCES.md` | Simple. Benchmarks are facts with attribution; no copied review text. |
| D15 | Platforms | Windows 10/11, macOS 13+, Ubuntu 22.04+ | GLFW + OpenGL 3.3 covers all three. |

## 3. Architecture

```
            +-----------------------+      +----------------------+
            |   ssembl-gui (ImGui)  |      |  ssembl-cli (CLI11)  |
            +-----------+-----------+      +----------+-----------+
                        |   uses the same public API   |
            +-----------v------------------------------v-----------+
            |                    ssembl_core                       |
            |                                                      |
            |  catalog/      Part types, Catalog, loaders, search  |
            |  build/        Build, BuildSet, serialization        |
            |  compat/       RuleEngine, Rule, Issue (err/warn/info)|
            |  sim/          PerfModel (FPS), PowerModel,          |
            |                ThermalModel, AcousticModel,          |
            |                StorageModel, PriceModel              |
            |  score/        Scores (gaming, workstation, value,   |
            |                efficiency), Tiering                  |
            |  advisor/      Bottleneck analysis, Recommendations, |
            |                Upgrade search, Budget optimizer      |
            |  report/       Markdown/HTML/CSV export              |
            +----------------------------+-------------------------+
                                         |
                              data/ (JSON catalog, games,
                              rules.json, calibration.json)
```

**Data flow for one simulation:** `Build` → `RuleEngine::check()` → list of `Issue`s → if no blocking errors, `Simulator::run(build, Scenario)` → `SimResult` (fps per game/res, bottleneck, power, temps, noise, load times, cost) → `Scorer` → `Advisor` → UI/CLI/report.

**Scenario** = resolution (1080p/1440p/4K), quality preset, ray tracing on/off, upscaling mode (off/quality/balanced/performance), frame generation (off/2×/4×), game list or "suite average", ambient temperature, workload (gaming / rendering / mixed).

### Core types (sketch)

```cpp
namespace ssembl {
enum class Socket { AM4, AM5, LGA1700, LGA1851, LGA1954 };
enum class MemType { DDR4, DDR5 };
enum class FormFactor { EATX, ATX, MATX, ITX };
enum class Severity { Error, Warning, Info };

struct Price { double usd; std::chrono::year_month_day asOf; std::string source; };
struct DataQuality { enum class Tag { Verified, Spec, Estimate, Unverified } tag; std::string note; };

struct Cpu {
  std::string id, brand, model, arch; Socket socket; int cores, threads;
  double baseGHz, boostGHz; int l3MB; int tdpW, maxPowerW; bool hasIgpu;
  MemType mem; int officialMemMTs; int pcieGen; bool coolerIncluded;
  double gamingIndex;        // 9800X3D = 100 at 1080p, RTX 5090
  double mtIndex;            // multi-thread index
  double thermalDensityK;    // k_family in thermal model
  std::vector<std::string> chipsets; std::optional<std::string> minBios;
  Price price; Price msrp; DataQuality dq;
};
// Gpu, Motherboard, MemoryKit, Storage, Psu, Case, Cooler follow the same pattern.

struct Build { std::string name; std::string cpu, gpu, board, cooler, psu, pcCase;
               std::vector<std::string> memory, storage; std::vector<FanSpec> fans; };

struct Issue { std::string ruleId; Severity sev; std::string message, fix; std::vector<std::string> parts; };
}
```

## 4. Repository layout

```
ssembl/
├── CMakeLists.txt
├── CMakePresets.json
├── vcpkg.json
├── README.md
├── docs/                 PRD.md, plan.md, models.md (formulas), data-guide.md
├── data/
│   ├── catalog/          cpus.json, gpus.json, motherboards.json, memory.json,
│   │                     storage.json, psus.json, cases.json, coolers.json
│   ├── games.json        per-game scaling factors (CPU weight, VRAM need, RT cost)
│   ├── rules.json        thresholds for the rule engine
│   ├── calibration.json  model constants (PSU factor, R_th, k_family, compression)
│   ├── presets/          starter builds (budget, 1440p sweet spot, 4K, workstation, SFF)
│   ├── schema/           JSON Schemas for every file above
│   └── SOURCES.md
├── tools/
│   ├── xlsx_to_json.py   imports the research datasheet into catalog JSON
│   └── validate_data.py  schema + sanity checks (CI)
├── src/
│   ├── core/             catalog/, build/, compat/, sim/, score/, advisor/, report/
│   ├── cli/              main.cpp, commands
│   └── gui/              app, panels (Catalog, Builder, Results, Compare, Advisor)
├── tests/
│   ├── unit/             per-module Catch2 tests
│   ├── rules/            one fixture build per compatibility rule (pass + fail)
│   └── golden/           reference builds + expected outputs (FPS within tolerance)
└── .github/workflows/    ci.yml (build + test on Windows/macOS/Linux), data.yml
```

## 5. Data pipeline

1. **Source of truth for research:** `ssembl_pc_parts_datasheet_dec2026.xlsx` (19 tabs, ~350 rows) plus the narrative report.
2. **Import:** `tools/xlsx_to_json.py` maps each tab to a catalog file, normalizes units (MHz, W, mm, USD), splits combined fields (e.g. "16/32" → cores, threads), and converts the quality tags (`[V]`, `[S#]` → Verified; `[K]`, `[BK]`, `†` → Spec; `[E]`, `EST` → Estimate; `U` → Unverified) into a `dq` field.
3. **Fill gaps before v1.0:** the research flagged weak spots (absolute CPU benchmarks and power, GPU card length and slot width, older-GPU street prices, some case/cooler dimensions, RAM height). A data task per category fills these from manufacturer pages and TechPowerUp, and every Unverified row must be upgraded or removed before release.
4. **Validate:** JSON Schema + `validate_data.py` (no duplicate ids, every board's chipset exists, every CPU's chipsets exist, prices dated, indices in range) runs in CI.
5. **Refresh cadence:** prices monthly; specs when new parts launch (Zen 6 and Nova Lake/LGA1954 are expected in 2027, so the socket and chipset enums already include LGA1954 and the 900-series).
6. **Versioning:** `data/catalog/VERSION` with a date; the app shows "Prices as of …" everywhere.

## 6. Simulation engine design

Every model lives in `sim/`, reads constants from `calibration.json`, and returns both a value and an **explanation trace** (list of factors applied) so the UI can show "why".

### 6.1 FPS model
- `gpuFps(gpu, res, rt) = suiteFps[gpu][res][rt]` from the Tom's Hardware 2026 hierarchy (26 GPUs, 1080p/1440p/4K, raster and RT). Missing cards are scaled from relative index.
- Modifiers: game factor (`games.json`), quality preset, VRAM penalty (0.6–0.7× when VRAM < game need at res; down to 0.35× for 8 GB at 4K RT), PCIe penalty for x8 cards on Gen3 slots, upscaling multiplier, frame-gen multiplier (reported separately as "displayed fps" vs "rendered fps").
- `cpuFps(cpu, game) = baseCpuFps[game] × cpu.gamingIndex/100 × memFactor × cacheBonus(game)`; resolution does not change CPU-limited fps (that is what produces the "gap compression" at 4K).
- `fps = softmin(cpuFps, gpuFps)` with `softmin(a,b) = (a^-p + b^-p)^(-1/p)`, p≈4–6 (calibrated), which reproduces the gradual transition seen in reviews.
- 1% lows = fps × lowRatio(cpu, mem, vram headroom).
- Bottleneck = which side limits and by how much (% GPU utilization estimate).

### 6.2 Power model
`systemW = gpu.tgp + cpu.maxPower + 75 W (+ per-drive, per-fan, per-AIO terms)`; gaming draw uses ~0.9× TGP and the CPU's gaming wattage; `psuMin = max(vendorRec, roundUp(systemW × 1.25))`; warn > 80% sustained load, error > 100%; check native 12V-2x6 presence and ATX 3.x for transient tolerance; efficiency curve gives wall draw and yearly energy cost (user sets $/kWh and hours/day).

### 6.3 Thermal and acoustic model
`T_cpu = T_ambient + caseRise(case airflow, fans, total heat) + P_cpu × R_th(cooler) × k_family(cpu)`; if `T_cpu ≥ Tjmax`, solve for the sustainable power and derate multithread score (and gaming if severe). Noise is the logarithmic sum of fans at the chosen fan curve. Anchors from the research: R_th ≈ 0.21 (NH-D15 G2), 0.23 (LF III 360), 0.35 (Phantom Spirit) °C/W; k_family ≈ 1.5–1.8 for single-CCD AMD.

### 6.4 Storage model
Load-time multiplier vs Gen4: Gen5 ≈ 0.96, Gen3 ≈ 1.27, SATA SSD and HDD from a small table; capacity check against the user's game library size.

### 6.5 Price and value model
Sum of dated prices, optional "market trend" toggle (GPU +6%/month drift, DRAM contract forecast), price-to-MSRP ratio per part, cost per fps, cost per multithread point, and a "where the money went" breakdown.

### 6.6 Scores
0–100 scores for Gaming (per resolution), Workstation, Value, Efficiency, Thermals/Acoustics, Upgradeability (socket longevity, spare DIMM/M.2 slots, PSU headroom), plus a build tier label (Entry / Mainstream / High-end / Enthusiast).

### 6.7 Advisor
- **Rule-based feedback**: each Issue carries a fix suggestion ("Choose a case with ≥ 340 mm GPU clearance, e.g. …").
- **Bottleneck guidance**: "At 1440p your CPU limits you in 4 of 8 games; a 9800X3D would add ~18 fps for $X."
- **Balance checks**: GPU/CPU price ratio, VRAM vs target resolution, 16 vs 32 GB RAM, overspending on Gen5 SSD or Z-series board without OC.
- **Upgrade search**: for each slot, evaluate alternatives in the catalog and rank by Δscore per extra dollar.
- **Budget optimizer** (v1.1): greedy + local search over the catalog to maximize a target score under a budget and constraints.

## 7. Milestones

Estimates assume one developer working part-time; adjust as needed.

| Milestone | Scope | Exit criteria | Est. |
|---|---|---|---|
| **M0 Foundations** | Repo skeleton, CMake presets, vcpkg, CI on 3 OSes, clang-format/clang-tidy, Catch2, docs folder (PRD + plan) | Green CI on empty core lib and test | 1 wk |
| **M1 Data** | JSON schemas, `xlsx_to_json.py`, catalog for all 8 categories, `games.json`, `rules.json`, `calibration.json`, validation script | All datasheet rows imported; validator passes; DQ tags preserved | 2 wks |
| **M2 Core + compatibility** | Part types, catalog loader/search, Build + serialization, RuleEngine with all ~20 rules (socket, memory type/slots/speed, chipset OC, BIOS, PCIe, board↔case, GPU length incl. radiator, cooler height, radiator mount, RAM clearance, PSU fit/form factor, connectors, wattage) | Each rule has pass/fail fixture tests; CLI `ssembl check build.json` works | 2 wks |
| **M3 Simulation** | FPS, power, thermal, acoustic, storage, price models with explanation traces; scores | Golden tests: GPU-limited suite FPS within ±5% of source data; mixed CPU/GPU cases within ±10–15% of review data; CLI `ssembl sim` | 3 wks |
| **M4 GUI** | ImGui app: Catalog browser with filters, Builder slots with live compatibility, Results dashboard (ImPlot charts), multi-build Compare (up to 4), save/load | Usability pass on 5 starter builds; 60 fps UI; sim < 50 ms | 3 wks |
| **M5 Advisor + reports** | Bottleneck guidance, balance checks, upgrade search, onboarding wizard ("budget + use + resolution" → starter build), Markdown/HTML/CSV export | Advisor gives ≥ 1 actionable suggestion on every unbalanced preset | 2 wks |
| **M6 Hardening + v1.0** | Data gap-filling (remove all Unverified), calibration pass, packaging (Windows installer/zip, macOS .app, Linux AppImage), user docs | Release checklist in PRD met | 2 wks |
| **v1.1+** | Budget optimizer, price trend charts, workstation benchmarks, 2027 platforms (Zen 6, Nova Lake LGA1954), community catalog packs | — | — |

## 8. Testing and accuracy strategy
- **Unit tests** per module (parsers, rules, each model function).
- **Rule fixtures**: for every rule, at least one build that passes and one that fails, with the expected message.
- **Golden builds**: ~15 reference builds whose real-world results are known from reviews (e.g. 9800X3D + RTX 5090 at 1080p; 250K Plus + RX 9060 XT 16 GB at 1440p). CI fails if outputs drift outside tolerance.
- **Calibration harness**: `ssembl-cli calibrate` fits soft-min exponent, game factors and CPU base fps against the benchmark tables and writes `calibration.json`; report error stats (MAPE).
- **Property tests**: more expensive same-family GPU never yields lower GPU-limited fps; higher PSU wattage never adds errors; etc.
- **Sanitizers** (ASan/UBSan) on Linux CI; clang-tidy on PRs.

## 9. Risks and mitigations
| Risk | Mitigation |
|---|---|
| Benchmark data gaps (absolute CPU scores, card lengths) | DQ tags shown in UI; data tasks in M1/M6; ranges instead of single numbers where uncertain. |
| Prices change monthly | Dated snapshots, "as of" labels, trend toggle, monthly refresh script. |
| Model accuracy disputed | Explanation traces, published formulas (`docs/models.md`), golden-test tolerances, confidence ranges in UI. |
| New platforms in 2027 | Enums and schemas already include LGA1954 / 900-series; catalog-only update for Zen 6 (AM5). |
| ImGui look feels "tool-like" | Custom theme, fonts and icons in M4; front end is replaceable thanks to the core/UI split. |
| Scope creep (budget optimizer, game-by-game data) | Kept in v1.1; PRD marks P0/P1/P2. |

## 10. Next steps
1. Commit `docs/PRD.md` and `docs/plan.md` to the repo and set up M0.
2. Start M1 by converting the datasheet into catalog JSON.
3. Fill the flagged data gaps in parallel with M2.

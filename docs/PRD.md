# ssembl: Product Requirements Document (PRD)

_Version 1.0 · 15 Dec 2026 · Owner: k · Status: Draft for review_
_Repo: [ktt-tran/ssembl](https://github.com/ktt-tran/ssembl) · Companion docs: [Build plan](ssembl_plan.md) · [Parts datasheet](../research/ssembl_pc_parts_datasheet_dec2026.xlsx) · [Research report](../research/PC%20components%20datasheet%20Dec%202026.md)_

---

## 1. Summary

ssembl is a cross-platform desktop PC build simulator written in C++20. Users pick parts from a researched, dated catalog of current components (CPUs, GPUs, motherboards, DDR5 memory, storage, PSUs, cases, CPU coolers), and ssembl:

1. **Checks compatibility**: socket, memory, chipset features, physical fit, power and connectors, with clear errors, warnings and fixes.
2. **Simulates performance**: estimated average and 1% low FPS per game, resolution, ray tracing and upscaling setting; CPU/GPU bottleneck; multithread performance; storage load times.
3. **Simulates the physical system**: power draw and PSU headroom, CPU temperature and throttling, noise, yearly energy cost.
4. **Shows cost and value**: total price with dates, cost per frame, where the money went, and price vs MSRP.
5. **Compares several builds** side by side.
6. **Guides the user**: explains each number, flags imbalance, and recommends the upgrade or swap with the best return per dollar.

## 2. Problem and opportunity

Existing tools split the job. Part pickers check fit and price but say little about performance; benchmark sites give FPS for single parts but not for the user's combination; calculators cover only power. Users, especially first-time builders, must stitch these together and still cannot answer "Is this build balanced?", "What will I get at 1440p?" or "Where should my next $200 go?".

December 2026 makes this harder. The AI-driven memory shortage moved prices sharply: a 32 GB DDR5-6000 kit went from about $72–90 in 2025 to about $370–530, GPUs sell at 1.3–3.3× MSRP (RTX 5070 Ti ≈ $1,400, RTX 5090 ≈ $6,549), and SSDs cost about 2–3× 2025 levels, while CPUs sell below MSRP. The usual rules of thumb for splitting a budget no longer hold, so a tool that models trade-offs with current data is more useful than ever.

## 3. Goals and non-goals

### Goals
- G1. Let a user build and validate a complete PC in under 5 minutes, with zero false "compatible" results for the rules covered.
- G2. Give FPS estimates that land within ±10% of published review averages for GPU-bound cases and ±15% for CPU-bound or mixed cases on the golden test set.
- G3. Make every number explainable (which factors produced it) and show data confidence.
- G4. Support at least 4 builds compared side by side.
- G5. Give actionable, ranked feedback on every build.
- G6. Run fully offline, start in < 2 s, and re-simulate in < 50 ms after any change.

### Non-goals (v1)
- Buying parts or live price scraping (prices are dated snapshots; a refresh tool updates them).
- Laptops, prebuilt systems, servers, multi-GPU, custom water loops.
- Per-frame physics or real hardware emulation; models are calibrated analytics.
- Overclocking simulation beyond memory profiles (EXPO/XMP) and default power limits.
- Accounts, cloud sync or a web version (the core is kept UI-agnostic so these can come later).

## 4. Users and personas

| Persona | Needs | Key features |
|---|---|---|
| **First-time builder** ("Maya", $1,500 budget, 1440p gaming) | Safe choices, plain explanations, no incompatible parts | Guided wizard, live compatibility, advisor, starter presets |
| **Enthusiast optimizer** ("Dev", upgrading a GPU, chasing 4K high-refresh) | Precise numbers, bottleneck insight, comparisons | Per-game FPS, soft-min bottleneck view, compare 4 builds, upgrade search |
| **Creator / workstation user** ("Sam", rendering + gaming) | Multithread performance, thermals, noise, PSU headroom | Workstation score, thermal and noise model, power model |
| **Budget hunter** ("Leo", tight budget in a high-price market) | Best value per dollar, where to cut | Cost per fps, money breakdown, value score, budget warnings |
| **Educator / content creator** | Clear visuals and exports | Charts, HTML/Markdown reports, shareable build files |

## 5. User stories (prioritized)

P0 = required for v1.0, P1 = should have for v1.0, P2 = later.

| ID | As a… | I want to… | So that… | Pri |
|---|---|---|---|---|
| US1 | builder | pick a part for each slot from a filterable, sortable catalog | I can assemble a build quickly | P0 |
| US2 | builder | see incompatible parts greyed out or flagged as I pick | I never create a build that won't work | P0 |
| US3 | builder | see total cost, price dates and price vs MSRP | I know what I'm paying and when prices were checked | P0 |
| US4 | gamer | see average and 1% low FPS per game at 1080p/1440p/4K with RT and upscaling options | I know what experience to expect | P0 |
| US5 | gamer | see whether my CPU or GPU limits each game and by how much | I know what to upgrade | P0 |
| US6 | builder | see estimated power draw and whether my PSU has enough headroom and the right connectors | the system is stable and safe | P0 |
| US7 | builder | see CPU temperature, throttling risk and noise | I choose an adequate cooler and case | P0 |
| US8 | builder | keep several builds and compare them side by side | I can choose between options | P0 |
| US9 | builder | get ranked suggestions with estimated gain and cost | I know how to improve the build | P0 |
| US10 | builder | save, load and export a build | I can share it or come back later | P0 |
| US11 | beginner | answer budget, use and resolution questions and get a starter build | I have a sensible starting point | P1 |
| US12 | builder | see why a number is what it is (explanation trace + confidence) | I can trust the results | P1 |
| US13 | builder | see yearly energy cost for my usage | I understand running costs | P1 |
| US14 | power user | use a CLI to check/simulate builds from JSON | I can script comparisons | P1 |
| US15 | budget hunter | have the tool find the best build for a budget and target | I don't have to search by hand | P2 |
| US16 | builder | see price trends and "wait vs buy now" hints | I can time purchases | P2 |
| US17 | creator | see rendering/compile performance estimates | I can size a workstation | P2 |

## 6. Functional requirements

### 6.1 Parts catalog (FR-CAT)
- **FR-CAT-1 (P0)** Categories: CPU, GPU, Motherboard, Memory kit, Storage, PSU, Case, CPU cooler; plus case fans (P1).
- **FR-CAT-2 (P0)** Initial catalog from the Dec 2026 research datasheet: ~31 CPUs, ~28 GPUs, ~24 motherboards and 16 chipsets, ~19 memory kits, ~19 drives, ~18 PSUs, ~21 cases, ~25 coolers. Rumored/unreleased parts (Zen 6, Nova Lake, RTX 50 Super, Arc B770) are excluded from the purchasable catalog but listed in a "Coming 2027" view (P2).
- **FR-CAT-3 (P0)** Every part stores: id, brand, model, category specs (below), MSRP, street price with date and source, release date, and a data-quality tag (Verified / Spec / Estimate / Unverified) per record and, where relevant, per field.
- **FR-CAT-4 (P0)** Required specs per category:
  - **CPU**: socket, architecture, cores/threads (P/E), base/boost clock, L3, TDP and max power, iGPU, memory type and official speed, PCIe gen/lanes, bundled cooler, compatible chipsets, minimum BIOS note, gaming index (9800X3D = 100), multithread index, thermal factor, Tjmax.
  - **GPU**: architecture, VRAM size/type/bus, shaders, boost clock, TGP, power connector(s), vendor PSU recommendation, PCIe gen and lane width, length (mm), slot width, suite FPS at 1080p/1440p/4K raster and RT, upscaler and frame-gen support (DLSS 4/4.5 MFG, FSR 4, XeSS 2).
  - **Motherboard**: socket, chipset, form factor, back-connect flag, DIMM slots, memory type, max capacity and rated speed, M.2 count (and Gen5 count), x16 slot gen, Wi-Fi, CPU/memory OC support (from chipset), EPS connector count.
  - **Memory kit**: type, capacity, module count, speed, CAS, voltage, EXPO/XMP, CUDIMM flag, module height.
  - **Storage**: interface (PCIe 5/4/3, SATA, HDD), form factor, capacity, sequential and random performance, DRAM/HMB, TBW, heatsink need.
  - **PSU**: wattage, 80 Plus and Cybenetics rating, ATX version (3.0/3.1), native 12V-2x6 count, EPS count, modularity, form factor (ATX/SFX), length, warranty.
  - **Case**: type, supported board sizes, back-connect support, max GPU length (and with front radiator), max cooler height, radiator support per position, included fans, PSU type and max length, drive bays, airflow class.
  - **Cooler**: type (air/AIO size/low profile), height or radiator size and thickness, socket support, thermal resistance (°C/W) or rated TDP, noise, RAM clearance.
- **FR-CAT-5 (P0)** Search, filter (any spec, price range, brand, compatibility with current build) and sort (price, performance, value).
- **FR-CAT-6 (P1)** Users can add custom parts locally (stored in a user catalog file, marked "User-entered").
- **FR-CAT-7 (P0)** Catalog shows a global "Prices as of <date>" label; catalog files are versioned.

### 6.2 Build management (FR-BLD)
- **FR-BLD-1 (P0)** A build has slots: CPU, cooler, motherboard, memory (1–4 kits/modules), GPU (0–1; iGPU allowed), storage (1–n), PSU, case, extra fans.
- **FR-BLD-2 (P0)** Create, rename, duplicate, delete builds; at least 8 open at once.
- **FR-BLD-3 (P0)** Save/load `.ssembl` JSON files with schema version; load fails gracefully on missing parts (shows "part not in catalog").
- **FR-BLD-4 (P0)** Starter presets: Budget 1080p, 1440p Sweet Spot, 4K Enthusiast, Creator Workstation, Small Form Factor, Quiet Build.
- **FR-BLD-5 (P1)** Undo/redo for slot changes.

### 6.3 Compatibility engine (FR-CMP)
Each rule produces an Issue with severity (**Error** blocks "valid", **Warning** works but is risky or suboptimal, **Info** for tips), message, affected parts and a suggested fix. Thresholds live in `rules.json`.

| Rule | Check | Severity |
|---|---|---|
| CMP-01 | CPU socket = board socket (AM5, LGA1851, LGA1700; LGA1954 from 2027) | Error |
| CMP-02 | CPU supported by board chipset; BIOS update needed (e.g. 200S Plus, Ryzen 9000 on older AM5 boards) | Warning |
| CMP-03 | Memory type matches board (AM5/LGA1851 DDR5 only; LGA1700 DDR4 or DDR5 per board) | Error |
| CMP-04 | Module count ≤ board DIMM slots; total capacity ≤ board max | Error |
| CMP-05 | Effective memory speed = min(kit, board, CPU rating); 4-DIMM speed penalty; single stick = single-channel warning | Warning/Info |
| CMP-06 | EXPO/XMP availability by chipset (no XMP on H810); CPU OC only on B650/B850/X670/X870/Z790/Z890 | Info |
| CMP-07 | Board form factor supported by case; back-connect board requires case support | Error |
| CMP-08 | GPU length ≤ case max − front radiator/fan thickness | Error |
| CMP-09 | GPU slot width fits case expansion slots (P1) | Error |
| CMP-10 | Air cooler height + 3 mm margin ≤ case limit | Error (Warning within margin) |
| CMP-11 | Radiator size supported at chosen position; top radiator vs RAM height clearance | Error/Warning |
| CMP-12 | RAM module height vs air cooler clearance | Warning |
| CMP-13 | Cooler supports CPU socket (mounting kit) | Error |
| CMP-14 | PSU form factor and length fit the case | Error |
| CMP-15 | PSU wattage ≥ computed minimum; load > 80% sustained | Error / Warning |
| CMP-16 | GPU 16-pin connector vs PSU native 12V-2x6 (adapter = warning); 8-pin count | Warning/Error |
| CMP-17 | CPU EPS needs vs board/PSU EPS connectors | Error |
| CMP-18 | GPU absent and CPU has no iGPU (e.g. "F" SKUs) | Error |
| CMP-19 | PCIe link: x8 GPU on PCIe 3.0 slot (B840) performance penalty; Gen5 SSD in Gen4 slot runs at Gen4 | Info |
| CMP-20 | M.2 drive count ≤ board M.2 slots | Error |
| CMP-21 | Cooler capacity vs CPU power (throttling expected) | Warning |
| CMP-22 | No storage selected / no OS drive | Error |

### 6.4 Performance simulation (FR-PERF)
- **FR-PERF-1 (P0) Scenario controls**: resolution (1080p, 1440p, 4K; ultrawide P2), quality (Medium/High/Ultra), ray tracing (off/on), upscaling (off/Quality/Balanced/Performance), frame generation (off/2×/MFG 3–4×, only where supported), game list.
- **FR-PERF-2 (P0) Game library**: at least 12 representative titles with factors for CPU weight, VRAM need per resolution, RT cost and cache sensitivity (e.g. Cyberpunk 2077, Counter-Strike 2, Fortnite, Black Myth: Wukong, Call of Duty, Baldur's Gate 3, Starfield, Alan Wake 2, Valorant, Microsoft Flight Simulator 2024, Marvel Rivals, Forza Horizon 5), plus "Suite average".
- **FR-PERF-3 (P0) Model** (details in plan §6.1):
  - GPU-limited fps from the suite tables (Tom's Hardware 2026 hierarchy) × game factor × quality × RT ratio × VRAM penalty × PCIe penalty × upscaler gain.
  - CPU-limited fps = game base × CPU gaming index × memory factor × cache bonus; independent of resolution.
  - fps = soft-min(CPU-limited, GPU-limited).
  - Frame generation is shown as "displayed fps" with "rendered fps" next to it and a latency note.
  - 1% lows from a ratio that depends on CPU, memory and VRAM headroom.
- **FR-PERF-4 (P0)** Bottleneck output per game: limiting component, % headroom of the other component, estimated GPU utilization.
- **FR-PERF-5 (P0)** Results shown as a range (e.g. 88–102 fps) with a confidence level derived from the data-quality tags.
- **FR-PERF-6 (P1)** Workstation estimates: Cinebench-style multithread and single-thread indices, relative render/compile time.
- **FR-PERF-7 (P1)** Storage: estimated game load-time multiplier vs PCIe 4.0 (Gen5 ≈ 0.96×, Gen3 ≈ 1.27×, SATA and HDD slower) and boot-time class.

### 6.5 Power, thermal and acoustic simulation (FR-PHY)
- **FR-PHY-1 (P0) Power**: gaming draw and peak draw; `system_W = GPU TGP + CPU max power + 75 W + extras`; `PSU_min = max(GPU vendor recommendation, roundUp(system_W × 1.25))`; PSU load % at gaming and peak; ATX 3.1 transient note.
- **FR-PHY-2 (P1) Energy cost**: wall power via efficiency curve; yearly kWh and cost from user's $/kWh and hours/day.
- **FR-PHY-3 (P0) CPU thermals**: `T_cpu = T_ambient + case_rise + P × R_th(cooler) × k_family(cpu)`; if ≥ Tjmax, compute sustainable power and the resulting performance loss.
- **FR-PHY-4 (P1) GPU thermals**: simple model using case airflow class and TGP; flags hot cases.
- **FR-PHY-5 (P1) Noise**: logarithmic sum of fans/pump at load; quiet/average/loud label.
- **FR-PHY-6 (P0)** Ambient temperature setting (default 22 °C).

### 6.6 Cost and value (FR-COST)
- **FR-COST-1 (P0)** Total price, per-part price with date, price vs MSRP badge, share of budget per category (chart).
- **FR-COST-2 (P0)** Value metrics: $ per average fps (at chosen scenario), $ per multithread point, value score.
- **FR-COST-3 (P0)** Budget input with over/under indicator.
- **FR-COST-4 (P2)** Price trend toggle and "wait vs buy" hint from dated price history.

### 6.7 Scores and tiering (FR-SCR)
- **FR-SCR-1 (P0)** 0–100 scores: Gaming (per resolution), Workstation, Value, Efficiency (fps per watt), Thermals & Acoustics, Upgradeability (socket roadmap, free DIMM/M.2 slots, PSU headroom).
- **FR-SCR-2 (P0)** Overall tier label: Entry / Mainstream / High-end / Enthusiast, plus a "target resolution" recommendation (e.g. "Best at 1440p high refresh").
- **FR-SCR-3 (P1)** Score breakdown showing contributing factors.

### 6.8 Comparison (FR-CMPR)
- **FR-CMPR-1 (P0)** Compare 2–4 builds: table of parts, price, scores, FPS per game/resolution, power, temps, noise; best value per row highlighted.
- **FR-CMPR-2 (P0)** Charts: grouped bars for FPS, radar for scores, stacked bars for cost.
- **FR-CMPR-3 (P1)** Diff view: "Build B costs $340 more and gives +22% at 1440p, mainly from the GPU".

### 6.9 Advisor and guidance (FR-ADV)
- **FR-ADV-1 (P0)** Every Issue has a plain-language explanation and a concrete fix, with suggested catalog parts where possible.
- **FR-ADV-2 (P0)** Balance checks: CPU-bound or GPU-bound at the target resolution; GPU share of budget too low or high; VRAM below target-resolution need (8 GB at 1440p/4K); 16 GB vs 32 GB RAM; paying for Z-series/X870E without overclocking; Gen5 SSD for gaming only; PSU oversize or undersize; cooler too weak or overkill.
- **FR-ADV-3 (P0)** Upgrade suggestions: for each slot, rank catalog alternatives by Δ(target score) per extra dollar and show the top 3 with estimated gain.
- **FR-ADV-4 (P1)** Onboarding wizard: budget, main use (gaming/creator/mixed), resolution and refresh target, size preference, noise preference → starter build + explanation.
- **FR-ADV-5 (P1)** Explanation trace for any number ("Cyberpunk 1440p: GPU-limited 74 fps (suite 96.4 × game 0.82 × RT off × VRAM ok), CPU-limited 140 fps → 73 fps").
- **FR-ADV-6 (P1)** Glossary tooltips for terms (TDP, CAS latency, 12V-2x6, EXPO, X3D, etc.).
- **FR-ADV-7 (P2)** Budget optimizer: best build for a budget and target under constraints.

### 6.10 Reports and export (FR-RPT)
- **FR-RPT-1 (P0)** Export a build or comparison to Markdown and HTML (with charts as images in HTML) and parts list to CSV.
- **FR-RPT-2 (P1)** Copy a short shareable summary to clipboard.

### 6.11 CLI (FR-CLI)
- **FR-CLI-1 (P1)** `ssembl-cli check <build>`, `sim <build> --res 1440p --rt on`, `compare <a> <b> ...`, `suggest <build>`, `catalog search ...`, `validate-data`, `calibrate`. Output as table or JSON.

## 7. User experience

### 7.1 Main window (docked panels)
1. **Catalog panel** (left): category tabs, search box, filters, sortable table with price, key specs, performance and a compatibility badge relative to the active build.
2. **Builder panel** (center-left): slot list with the chosen part, price, quick-swap dropdown and live issue icons; total price and budget bar at the bottom.
3. **Results dashboard** (center-right): score cards, FPS chart per game (bars with range whiskers), bottleneck meter, power gauge with PSU headroom, CPU temp and noise gauges, cost donut.
4. **Advisor panel** (right): issues (errors first), balance tips, top upgrade suggestions with "Apply" buttons.
5. **Compare view** (tab): up to 4 builds in columns with synced charts.
6. **Scenario bar** (top): resolution, quality, RT, upscaling, frame gen, game set, ambient temperature.

### 7.2 UX principles
- Live feedback: any change re-runs checks and simulation instantly.
- Colors: red = error, amber = warning, blue = info; never color alone (icons + text).
- Every number has a tooltip with its explanation and data confidence.
- Keyboard navigation, scalable UI (100–200%), dark and light themes.
- Plain language first, specs on demand.

## 8. Data requirements
- **DR-1** Initial data from the Dec 2026 research (datasheet tabs: CPUs, GPUs, GPU_Prices, GPU_FPS_Raster, GPU_FPS_RayTracing, Chipsets, Motherboards, Motherboards_Budget_ITX, RAM_Kits_US/EU, RAM_Price_Index, Rules_Platform, Storage_SSD, Storage_Prices, PSUs, PSU_by_GPU, Cases, Coolers, Rules_Physical, Sources).
- **DR-2** Known gaps to close before v1.0: absolute CPU benchmark scores and power draw, GPU card length and slot width for partner cards, legacy-GPU street prices, several case and cooler dimensions, RAM module heights, PSU lengths, per-game absolute FPS. No "Unverified" record ships in v1.0.
- **DR-3** All prices dated and in USD; currency conversion is P2.
- **DR-4** Sources listed in `data/SOURCES.md` and in-app "About data".
- **DR-5** Data refresh: prices monthly; new parts on launch. Planned 2027 events: Zen 6 on AM5 (catalog-only update) and Intel Nova Lake on LGA1954 with 900-series chipsets (new socket and chipset entries, already allowed by the schema).

## 9. Non-functional requirements

| ID | Requirement |
|---|---|
| NFR-1 | C++20, CMake, builds with MSVC 2022, GCC 13+, Clang 17+/AppleClang 15+. |
| NFR-2 | Windows 10/11, macOS 13+, Ubuntu 22.04+. |
| NFR-3 | Cold start < 2 s; full re-simulation < 50 ms; UI at 60 fps on integrated graphics. |
| NFR-4 | Memory use < 300 MB. Binary + data < 50 MB. |
| NFR-5 | Fully offline; no telemetry in v1. |
| NFR-6 | Core library has ≥ 80% line coverage; every compatibility rule has pass/fail tests. |
| NFR-7 | Accuracy targets (golden set): GPU-bound suite FPS ±10% (goal ±5%); mixed/CPU-bound ±15%; PSU recommendation within one standard size of vendor guidance; CPU temperature within ±8 °C of review data where available. |
| NFR-8 | Data files validated by JSON Schema in CI; app refuses to load invalid catalog and reports why. |
| NFR-9 | Accessibility: scalable fonts, keyboard navigation, color-blind-safe palette. |
| NFR-10 | Code quality: clang-format, clang-tidy, ASan/UBSan in CI; no warnings at `-Wall -Wextra`. |
| NFR-11 | Licensing: MIT code; third-party libraries MIT/zlib/BSD (ImGui, ImPlot, GLFW, nlohmann/json, CLI11, spdlog, Catch2). |

## 10. Technical approach (summary)
Core library `ssembl_core` (catalog, build, compat, sim, score, advisor, report) used by `ssembl-gui` (Dear ImGui + ImPlot + GLFW + OpenGL 3.3) and `ssembl-cli` (CLI11). JSON data via nlohmann/json, dependencies via vcpkg, tests with Catch2, CI on GitHub Actions for all three OSes. Full detail, repository layout and model formulas are in the [build plan](ssembl_plan.md).

## 11. Success metrics
- Golden-set accuracy meets NFR-7.
- 0 known false "compatible" results across rule fixtures.
- A new user completes a valid build in < 5 min in usability tests (5 testers).
- ≥ 90% of advisor suggestions rated "useful" by testers.
- Every preset build gets at least one actionable suggestion or an explicit "well balanced" verdict.

## 12. Release plan

| Release | Contents | Target |
|---|---|---|
| M0–M1 | Repo, CI, data pipeline, catalog JSON | Weeks 1–3 |
| M2 | Compatibility engine + CLI check | Weeks 4–5 |
| M3 | Simulation models + CLI sim, golden tests | Weeks 6–8 |
| M4 | GUI: catalog, builder, results, compare | Weeks 9–11 |
| M5 | Advisor, wizard, reports | Weeks 12–13 |
| **v1.0** (M6) | Data gaps closed, calibration, packaging, docs | Weeks 14–15 |
| v1.1 | Budget optimizer, price trends, workstation detail | +6 weeks |
| v1.2 | 2027 platforms (Zen 6, Nova Lake LGA1954), community catalog packs | When parts launch |

**v1.0 release checklist:** all P0 requirements done; NFR-3/6/7/8 met; no Unverified data; installers for 3 OSes; user guide and `docs/models.md` published.

## 13. Risks
| Risk | Impact | Mitigation |
|---|---|---|
| Benchmark gaps and estimates | Wrong FPS or power | Confidence ranges, DQ tags, gap-filling before v1.0, golden tests |
| Volatile 2026 prices | Stale costs | Dated prices, monthly refresh, "as of" labels |
| Model distrust | Users ignore results | Explanation traces, published formulas, conservative ranges |
| New platforms in 2027 | Catalog outdated | Schema ready for LGA1954/900-series; catalog-only updates |
| Scope creep | Late v1.0 | P0/P1/P2 discipline; optimizer and trends in v1.1 |

## 14. Decisions taken (previously open questions)
1. **Desktop app, not web**: user asked for C++; ImGui gives a fast native tool. Core stays UI-agnostic for a later WASM/web front end.
2. **Analytic models, not ML**: data set is small and users need explanations.
3. **USD only in v1** using US street prices; EU kit prices kept in the data for later.
4. **Rumored parts excluded** from the buildable catalog.
5. **JSON files over a database**: small, diffable, community-editable.
6. **Frame generation shown separately** from rendered fps to avoid inflated claims.

## 15. Glossary
- **Soft-min**: smooth minimum of CPU-limited and GPU-limited fps, modelling gradual bottleneck transition.
- **Gaming index**: CPU gaming performance relative to Ryzen 7 9800X3D (=100) at CPU-bound 1080p.
- **R_th**: cooler thermal resistance in °C per watt.
- **k_family**: multiplier for CPU heat density (single-CCD AMD ≈ 1.5–1.8).
- **12V-2x6**: 16-pin GPU power connector (up to 600 W) used by ATX 3.1 PSUs.
- **DQ tag**: data-quality label (Verified, Spec, Estimate, Unverified).

# ssembl

**ssembl** is a desktop PC build simulator. Pick a CPU, GPU, motherboard, memory, storage, power
supply, case and cooler, and ssembl tells you whether the parts work together and how the machine
will behave: frame rates per game and resolution, the bottleneck, power draw and the PSU you need,
CPU temperature and throttling, noise, load times, cost and value. It explains every number, compares
up to four builds side by side, and suggests the upgrade that buys the most performance per dollar.

![Results view](docs/images/gui-results.png)

* **Compatibility**: 22 rules (socket, chipset BIOS, memory type and speed, cooler and GPU clearance,
  radiator fit, PSU wattage and connectors, M.2 lanes, form factors, back-connect boards, ...), each
  with a plain-language fix and parts that would solve it.
* **Simulation**: explainable formulas, not a black box. Frame rate is the soft-min of a CPU limit
  and a GPU limit built from review data, with VRAM, PCIe, memory, ray tracing, upscaling and frame
  generation effects. See [docs/models.md](docs/models.md).
* **Advisor, wizard and optimizer**: balance checks, ranked upgrades and savings; a budget optimizer
  finds the best complete build for a budget and target under your constraints (keep a part, brand,
  noise and power limits, small form factor) and shows the runners-up.
* **Price trends**: launch price, dated street prices and a market-trend forecast for each part,
  with buy-now / wait hints and the cost of waiting for your build.
* **Compare and export**: up to 4 builds with a one-line verdict ("B costs $340 more and is 22 %
  faster at 1440p, mainly from the GPU"), Markdown, HTML (with charts), CSV and JSON reports.
* **Catalog**: 177 current parts with US street prices dated 15 Dec 2026, each tagged with its data
  quality. Data is plain JSON you can edit ([docs/data-guide.md](docs/data-guide.md)).

![Compare view](docs/images/gui-compare.png)

## Build

Needs CMake 3.25+, a C++20 compiler (GCC 13+, Clang 17+, MSVC 2022, Xcode 15+) and Git. Dependencies
(nlohmann/json, CLI11, Catch2, GLFW, Dear ImGui docking, ImPlot) are fetched by CMake.

```sh
cmake --preset release          # or: headless (no GUI), debug, asan, msvc
cmake --build --preset release
ctest --preset release
```

On Linux the GUI needs the X11 and OpenGL headers:
`sudo apt install libgl-dev libxrandr-dev libxinerama-dev libxcursor-dev libxi-dev`.

Binaries land in `build/<preset>/src/gui/ssembl-gui` and `build/<preset>/src/cli/ssembl-cli`, with a
copy of `data/` next to each.

## Use

Full walkthrough: [docs/user-guide.md](docs/user-guide.md). Prebuilt packages for Windows, macOS
and Linux (zip, dmg, AppImage, tar.gz) are attached to each GitHub release.

**Desktop app**: run `ssembl-gui`. Start from a preset (Presets menu) or the wizard (Tools > Build
wizard), click parts in the Catalog (red `!` marks parts that would conflict, hover for why), and
watch Results, Advisor and Compare update live. File > Save writes a `.ssembl` file;
File > Export writes Markdown, HTML or CSV.

**Command line**:

```sh
ssembl-cli presets                                     # the six starter builds
ssembl-cli check  data/presets/02-1440p-sweet-spot.ssembl
ssembl-cli sim    data/presets/02-1440p-sweet-spot.ssembl --res 4k --rt --upscaling quality --trace
ssembl-cli compare data/presets/01-budget-1080p.ssembl data/presets/02-1440p-sweet-spot.ssembl
ssembl-cli suggest data/presets/01-budget-1080p.ssembl
ssembl-cli wizard --budget 1500 --use gaming --res 1440p -o my-build.ssembl
ssembl-cli optimize --budget 2500 --res 4k --cpu-brand amd --max-noise 40 --alternatives 3
ssembl-cli prices gpu --history                        # price trends and buy/wait hints
ssembl-cli catalog gpu --max-price 700 --sort value
ssembl-cli export data/presets/*.ssembl -f html -o builds.html
ssembl-cli rules                                       # list CMP-01..22
```

Add `--json` to any command for machine-readable output.

## Layout

```
src/core     ssembl_core library: data loading, build model, rules, simulation, advisor, reports
src/cli      ssembl-cli (CLI11)
src/gui      ssembl-gui (Dear ImGui docking + ImPlot on GLFW/OpenGL 3.3)
data         JSON catalog, schemas, games, rules, calibration constants, presets
tests        Catch2: unit tests, a pass/fail fixture per rule, golden accuracy tests
tools        datasheet importer and data validator (Python)
docs         PRD, build plan, model formulas, data guide
```

## Accuracy and limits

The GPU-bound golden set reproduces the review tables exactly; mixed CPU/GPU, PSU and temperature
cases are held to +/-15 %. Many CPU and some GPU figures are still estimates and are marked as such
in the app, which widens the confidence range it shows. Prices are US street prices with their date;
v1 has no live price feed. Rumoured parts (Zen 6, Nova Lake, RTX 50 Super) are listed in
`data/catalog/upcoming.json` but not buildable.

## License

MIT. See [LICENSE](LICENSE).

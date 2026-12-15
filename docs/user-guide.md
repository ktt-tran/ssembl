# ssembl user guide

ssembl lets you plan a PC on paper: pick parts, see whether they fit together, and see how the
machine will perform before you buy anything. This guide covers the desktop app and the command
line tool.

## Install

| Platform | Download | Run |
|---|---|---|
| Windows 10/11 (x64) | `ssembl-<version>-windows-x64.zip` | Unzip anywhere, run `ssembl-gui.exe` |
| macOS 13+ | `ssembl-<version>-macos-*.dmg` | Drag `ssembl.app` to Applications. The first time, right-click > Open (the app is not notarized) |
| Linux (x86_64) | `ssembl-<version>-linux-x86_64.AppImage` | `chmod +x` it and run it |
| Linux (any) | `ssembl-<version>-linux-x86_64.tar.gz` | Unpack; binaries in `bin/`, data in `share/ssembl/data` |

Every package includes the command line tool `ssembl-cli` and the part catalog. To build from
source, see the README.

## The desktop app

![Results view](images/gui-results.png)

The window has six panels. Drag any tab to rearrange them; View > Reset layout restores the default.

**Scenario** (top bar) sets what you want to simulate: resolution, quality preset, ray tracing,
upscaling, frame generation, the main workload (gaming, rendering or mixed), room temperature,
electricity price, hours of use per day, the size of your game library, and which games to show.
*Prices in* prices every part as the market trend projects it some months ahead. Every panel
updates immediately when you change it.

**Build** (left) is the build you are editing. The tabs at the top switch between the builds in your
workspace; `+` adds an empty one. Click a slot name (CPU, GPU, ...) to browse that category in the
Catalog; `x` empties a slot. Memory and storage can hold several items. Below the parts you'll find
the total price and the compatibility report:

* **Error** (red): the build won't work, for example a CPU in the wrong socket or a GPU too long for
  the case.
* **Warning** (amber): it works but with a catch, for example a BIOS update before first boot, or a
  power supply running close to its limit.
* **Info** (blue): good to know, for example enabling EXPO/XMP for the memory's rated speed.

Each issue says how to fix it, and most offer one-click buttons with parts that solve it.

**Catalog** (bottom) lists every part in a category. Search by name or spec, cap the price, sort by
price, performance or value, or tick *Compatible only*. A red `!` means the part would add an error
to the current build; hover it to see why. **Use** puts the part in the build (**Set**/**Add** for
memory and storage). Hover the price to see the shop and date, and the *Data* column to see which
numbers are estimates.

**Results** (centre) shows the tier, the overall score and the resolution the build is best suited
for, then:

* **Games**: average fps, the likely range, 1% lows and the limiter (CPU, GPU or balanced) for each
  game. The chart shows the CPU limit, the GPU limit and the result side by side; the shorter bar is
  your bottleneck. Expand a game for the full working.
* **Power**: gaming and peak draw, the minimum PSU, how loaded your PSU is, and yearly energy cost.
* **Thermals & noise**: CPU temperature at full load and while gaming, whether the cooler lets the
  CPU throttle and by how much, GPU temperature and total noise.
* **Storage & memory**: effective memory speed and channels, game load time vs a PCIe 4.0 SSD,
  whether your library fits, and workstation (rendering) performance.
* **Cost**: price breakdown by part, with each price's date, how far it is above MSRP, its trend
  and a buy-now / wait / no-rush hint (hover it for the numbers), plus what waiting three months
  would cost. **History** opens the part in Price trends.

**Advisor** (right) gives a one-line verdict, then balance problems, the best upgrades ranked by
score gained per $100, and parts you could save money on. **Apply** changes the current build;
**Apply as new build** keeps the original so you can compare them.

**Compare** (tab next to Results) puts up to four builds side by side, highlights the best value in
each row and the parts that differ, and says in one line what the difference buys you.

### Menus

* **File**: new, duplicate or remove a build; open and save `.ssembl` files (all builds in the
  workspace); export a Markdown or HTML report of the compared builds or a CSV parts list; copy a
  short summary to the clipboard.
* **Presets**: six starting points from a $1,200 1080p build to a 4K enthusiast and a quiet build.
* **Tools > Build wizard**: enter a budget, main use, monitor resolution and whether small size or
  low noise matters. ssembl searches the catalog for the best complete, compatible build under that
  budget and explains its choice.
* **Tools > Budget optimizer**: the same search with full control. It optimizes for the scenario
  bar's workload and settings, and takes constraints: keep the current CPU, GPU or case, CPU and GPU
  brand, minimum memory and OS drive, maximum noise and peak power, small form factor, quiet, and
  integrated graphics. It shows the best build, three alternatives with a different CPU or GPU, and
  what limits the result. **Add** puts one in the workspace; **Add all and compare** opens them side
  by side.

  ![Budget optimizer](images/gui-optimizer.png)
* **Tools > Price trends**: price history for every part (launch price, dated street prices, today)
  with a forecast from the market trend, the market's outlook for the category and a buy-now / wait
  hint.

  ![Price trends](images/gui-price-trends.png)

## Command line

```sh
ssembl-cli presets                       # list the starter builds
ssembl-cli check my.ssembl               # compatibility report
ssembl-cli sim my.ssembl --res 4k --rt --upscaling quality --trace
ssembl-cli compare a.ssembl b.ssembl     # 2 to 4 builds
ssembl-cli suggest my.ssembl             # advisor
ssembl-cli wizard --budget 1500 --use gaming --res 1440p -o new.ssembl
ssembl-cli optimize --budget 2000 --res 1440p --require gpu=rtx-5070-ti --max-noise 40 -o best.ssembl
ssembl-cli prices                        # market trend per category
ssembl-cli prices gpu 5070 --history     # history, forecast and hint for matching parts
ssembl-cli prices --build my.ssembl      # what waiting 3 months would cost
ssembl-cli sim my.ssembl --price-months 6
ssembl-cli catalog cpu --sort value --max-price 300
ssembl-cli export a.ssembl b.ssembl -f html -o report.html
```

`--json` on any command prints machine-readable output. `--data <folder>` uses another data folder.

## How accurate is it?

ssembl uses published review data and simple formulas, all written down in
[models.md](models.md). For graphics-limited games it reproduces the review averages; mixed
CPU/GPU cases are held to within 15 %. Real results vary with the exact card model, BIOS, drivers and
game patches, so treat the numbers as a well-informed estimate. The fps range shown widens when
the underlying data is an estimate.

Prices are US street prices on the date shown next to each one. They change quickly, especially for
memory and graphics cards; check before you buy. Forecasts extend the latest market trend and do not
predict turns, such as a new GPU generation or the end of the memory shortage.

## Files

A `.ssembl` file is JSON listing one or more builds by part id. It's safe to edit by hand and to
share. The catalog lives in the `data` folder next to the app (see
[data-guide.md](data-guide.md) to edit it).

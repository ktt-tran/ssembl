# ssembl simulation models

Every number ssembl shows comes from a small, explainable formula. No machine learning, no black box:
each model also writes a plain-language trace (the "How this was worked out" lists in the app and
`ssembl-cli sim --trace`). Constants live in `data/calibration.json`, rule thresholds in
`data/rules.json`, so you can retune without recompiling.

Code: `src/core/sim.cpp` (models), `src/core/compat.cpp` (rules), `src/core/advisor.cpp` (advisor, wizard).

## 1. Frame rate

### GPU-limited fps

The GPU tables in the catalog are review averages over a multi-game suite at Ultra, measured with
the reference CPU (Ryzen 7 9800X3D). Those numbers still contain a small CPU limit, so we first take
it out by inverting the soft-min (section 1.3):

```
cpuRef  = suite.cpu_fps_ref (235)  x  rt_cpu_factor (0.90, ray tracing only)
ratio   = min(observed / cpuRef, 0.97)
gpuRaw  = observed x (1 - ratio^p)^(-1/p)
```

Then for a given game and settings:

```
gpuFps = gpuRaw x game.gpu_factor x game.rt_factor (RT only)
       x quality[Medium/High/Ultra] x upscaling[Off/Quality/Balanced/Performance]
       x vramPenalty x pcieFactor
```

* **VRAM**: each game lists VRAM needed per resolution (+ extra for RT). High needs 90 %, Medium 80 %,
  upscaling 90 %. Short by less than 30 %: x0.70; worse: x0.45; 8 GB card at 4K RT: x0.35.
* **PCIe**: the link runs at min(GPU, board, CPU) generation. x8 on Gen3: x0.93; x8 Gen5 card on
  Gen4: x0.98; x16 Gen3: x0.98.
* **No GPU** but the CPU has an iGPU: a fixed rough estimate, always marked *estimate*.

### CPU-limited fps

```
cpuFps = game.cpu_fps_ref x (gamingIndex / 100) x memFactor x cacheFactor
       x quality_cpu[setting] x rt_cpu_factor (RT) x 0.98 (upscaler cost)
       x coolingFactor (only if the CPU throttles: 0.6 + 0.4 x mtPerf)
```

* `gamingIndex` = CPU-bound 1080p performance relative to the 9800X3D (= 100).
* **Memory**: relative to DDR5-6000 CL30 (10 ns):
  `(MT/s / 6000)^(0.12 s) x (10 ns / latency)^(0.08 s)`, where `s = 2 x game.mem_sensitivity`
  (halved for X3D chips). One module: x0.82 (single channel).
* **Cache**: X3D +10 %, others -5 %, scaled by how cache-sensitive the game is.
* Effective memory speed = min(kit, board max, 5600 if 2 DIMMs per channel, CPU official speed if the
  chipset cannot run XMP/EXPO or kits are mixed). CAS scales down with the clock.

### Combining them: soft-min

```
fps = (cpuFps^-p + gpuFps^-p)^(-1/p),   p = 5
```

The slower side dominates but the faster one still matters a little, which matches real benchmarks
better than a hard `min`. **Limiter**: CPU if `cpuFps < 0.9 x gpuFps`, GPU if the reverse, otherwise
Balanced.

* **1% lows** = fps x (0.74 base, 0.80 X3D; -0.08 single channel; -0.15 VRAM short; -0.03 for 16 GB;
  +0.04 when GPU-bound), clamped to 0.3..0.95.
* **Frame generation** (shown separately, never mixed into "rendered fps"): displayed = fps x N x 0.9,
  capped by what the GPU supports, with an added latency note.
* **Confidence range**: +/- 6 % (verified) to +/- 20 % (unverified), from the data-quality tags of the
  limiting part and the game.

## 2. Power and PSU

```
peak     = GPU TGP + CPU max power + 75 W platform + 8 W/drive + 3 W/fan (+5 W AIO pump)
PSU_min  = max(GPU vendor recommendation, roundUp(peak x 1.25, 50 W))
gaming   = CPU gaming power + max(20 W, TGP x 0.9 x GPU utilisation) + platform/drives/fans
wall     = gaming / efficiency(80 Plus tier, -4 % below 20 % load, -2 % above 80 %)
yearly $ = wall x hours/day x 365 / 1000 x $/kWh
```

PSU warnings: peak above 80 % of the rating is a warning, above 100 % an error (CMP-11).

## 3. CPU temperature and throttling

```
caseRise/W = case_rise_per_w[airflow 1..5] x max(0.6, 1 - 0.05 x extra fans)
T_load     = T_ambient + caseRise/W x (CPU max + GPU idle) + CPU max x R_th x k_family
T_gaming   = T_ambient + caseRise/W x (CPU + GPU gaming) + CPU gaming x R_th x k_family
```

* `R_th` (degC/W) is the cooler's thermal resistance (catalog; bundled box coolers in calibration).
* `k_family` is a heat-density factor per CPU family (X3D and Arrow Lake run hotter per watt).
* If `T_load >= Tjmax` the CPU throttles. Sustained power = `(Tjmax - T_amb - rise) / (R_th x k)`,
  multithread performance kept = `(P_sustained / P_max)^0.3`.
* GPU temperature = ambient + case rise + 45 degC (+1 degC per 50 W over 250 W); above 83 degC is "hot".

## 4. Noise

Logarithmic sum under gaming load: `10 x log10(sum 10^(dBA_i / 10))` over case fans (27 dBA each),
the CPU cooler (rated noise minus 6 dBA when it runs cool, 2 dBA otherwise; AIO pump 25 dBA) and the
GPU (30 dBA + 2 dBA per 100 W TGP). Under 36 dBA = Quiet, under 42 = Average, otherwise Loud.

## 5. Storage

Game load time multiplier vs a PCIe 4.0 NVMe drive, by the OS drive's interface (Gen5 1.0 because
games are not bandwidth bound, Gen3 ~1.05, SATA ~1.3, HDD ~3). A Gen5 drive in a board without a Gen5
M.2 slot runs as Gen4. Capacity check: total minus 150 GB for the OS must hold the game library.

## 6. Scores (0-100)

| Score | Formula |
|---|---|
| Gaming (per resolution) | `100 x ln(fps / 30) / ln(240 / 30)` on the suite average |
| Workstation | `100 x MT score (after throttling) / 2400` |
| Value | gaming: suite fps per $1000 vs 60; rendering: MT points per $1000 vs 800 |
| Efficiency | suite fps per gaming watt vs 0.4 |
| Thermals | 100 - 2.5/degC over 80 - 3/dBA over 35 - 15 if throttling - 10 if GPU hot |
| Upgradeability | socket longevity + free DIMM slots + free M.2 + PCIe 5.0 slot + PSU headroom + airflow |
| Overall | weighted by workload (gaming: 50 % gaming, 15 % value, 10 % efficiency, 15 % thermals, 10 % upgradeability) |

Tier (Entry, Mainstream, High-end, Enthusiast) comes from the 1440p gaming score, or the workstation
score for rendering builds.

## 6b. Price trends

For each part, the history is its launch MSRP, the dated points in `data/prices/history.json` and the
current price. Its own trend is the compounded monthly change from the most recent street price at
least four weeks older than today's. The forecast applies the category's market drift *m* (percent a
month) to today's price: `price(t) = price_now x (1 + m/100)^t`. The same projection prices a build
when the scenario's *Prices in N months* is above zero.

Advice: **buy now** when the market rises at 2 %/month or more (unless the part itself has been
falling) or the part has risen at 2 %/month or more; **wait** when the market or the part falls at
2 %/month or more; otherwise **no rush**. The hint adds how far the part is above its launch price
and its lowest recorded price.

## 7. Advisor

* **Balance checks**: CPU or GPU limiting by a wide margin, RAM capacity and speed, PSU headroom,
  throttling, VRAM shortfall, poor value parts.
* **Upgrades**: for every slot, try each catalog alternative that keeps the build valid, re-simulate,
  and rank by target-score gain per extra $100. The list shows the best per slot plus the single
  biggest gain.
* **Savings**: cheaper parts that lose less than 1 point (never a slower storage class or less capacity).
* **Budget optimizer** (`optimize()`, also behind the wizard): maximizes

  `objective = target score - 1.5 x max(0, dBA - 36) [quiet only] - 0.25 x max(0, CPU load degC - 85) - 0.5 x total / budget`

  where the target score is the gaming scenario score, the workstation score, or their mean for mixed
  use (rendering adds 25 % of the gaming score so creators still get a usable GPU). Search:
  1. *Seeds*: every allowed CPU x GPU x three cheap, well-ventilated cases (or the required case), each
     with the cheapest compatible EXPO/XMP board, a memory kit of the target size, the cheapest drive
     of the target size, the cheapest non-throttling cooler that fits (the box cooler when it holds
     the CPU) and the cheapest ATX 3.x PSU that covers the minimum and the GPU's connectors.
  2. *Local search*: from the best seeds, try every single-part swap. After a swap the board, memory,
     cooler and PSU are repaired if they no longer fit; the swap is kept when the build still passes
     every rule with no errors, meets every constraint and raises the objective. Repeat until no swap
     helps. The best three seeds may change CPU and GPU; the runners-up keep their CPU/GPU pair so the
     alternatives stay distinct.

  Constraints are hard: budget, required and excluded parts, CPU/GPU brand, minimum memory and drive
  size, maximum noise and peak power, Mini-ITX only. The result lists which limits bind (budget used,
  noise or power within a margin of the limit). A 2,000 USD search simulates about 1,500-2,500 builds
  and takes under a second.

## 8. Accuracy

`ssembl-cli calibrate --all` replays the GPU-bound golden set (every GPU, resolution, raster and RT
with the reference CPU): mean error 0 % by construction. `tests/golden/golden_builds.json` holds mixed
CPU/GPU, PSU and temperature cases taken from reviews; the tests require GPU-bound within +/-10 % and
mixed within +/-15 %. Many CPU and some GPU numbers are still estimates (see `data/SOURCES.md` and the
*Data* column in the app); replace them as verified reviews come in.

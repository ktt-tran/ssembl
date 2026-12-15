# Changelog

All notable changes to ssembl. Versions follow [Semantic Versioning](https://semver.org/).

## [Unreleased]

## [1.1.0] - 2026-12-15

### Added
- Budget optimizer (FR-ADV-7): best build for a budget and target under constraints (required and
  excluded parts, brands, minimum memory and storage, maximum noise and peak power, small form
  factor, integrated graphics), with runners-up and the limits that bind. `ssembl-cli optimize` and
  Tools > Budget optimizer.
- Price history and trends (FR-COST-4): dated prices per part, market drift per category, forecasts
  and buy-now / wait / no-rush hints. Tools > Price trends with a chart, a trend column and "cost of
  waiting" in the Cost tab, a *Prices in N months* scenario setting, `ssembl-cli prices` and
  `--price-months`.

### Changed
- The build wizard uses the optimizer, so its picks improve (local search over every slot) and it
  keeps the CPU's bundled cooler when that is enough.

## [1.0.0] - 2026-12-15

First release.

### Added
- Catalog of 177 parts (CPUs, GPUs, motherboards, DDR5 kits, storage, PSUs, cases, coolers) with
  US street prices dated 15 Dec 2026 and a data-quality tag on every record.
- 22 compatibility rules (CMP-01 to CMP-22) with plain-language fixes and suggested parts.
- Explainable simulation: per-game fps with CPU/GPU soft-min bottleneck, ray tracing, upscaling,
  frame generation, VRAM and PCIe effects; power and PSU sizing; CPU temperature and throttling;
  noise; load times; cost, value and scores.
- Advisor (balance checks, ranked upgrades, savings) and a budget wizard.
- Compare up to 4 builds; Markdown, HTML, CSV and JSON reports.
- `ssembl-gui` desktop app (Dear ImGui) and `ssembl-cli` command line tool.
- Packages: Windows zip, macOS dmg, Linux AppImage and tar.gz.

### Data review
- CPU gaming indices from Tom's Hardware's CPU hierarchy and Cinebench 2024 scores from
  Notebookcheck; cooler, AIO, case, memory and PSU dimensions from manufacturer specifications;
  typical partner-card lengths for GPUs without a reference design. No record is left Unverified.

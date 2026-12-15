# Data guide

All part data is plain JSON under `data/`, checked against JSON Schemas in `data/schema/`.
You can edit it by hand, or regenerate it from the research datasheet.

## Layout

| Path | What it holds |
|---|---|
| `data/catalog/{cpus,gpus,motherboards,memory,storage,psus,cases,coolers}.json` | Buildable parts, one file per category |
| `data/catalog/chipsets.json` | Chipset capabilities (OC, memory OC, Gen5 M.2, GPU PCIe gen) used by the rules |
| `data/catalog/memory_eu.json`, `upcoming.json` | Reference only: EU prices and rumoured parts (not buildable in v1) |
| `data/catalog/VERSION` | Price date of the catalog |
| `data/games.json` | Benchmark suite plus 12 titles: GPU/CPU scaling factors, VRAM needs, RT factors |
| `data/rules.json` | Thresholds for the compatibility rules (margins, PSU headroom, 2DPC speed, ...) |
| `data/calibration.json` | Model constants (soft-min exponent, quality factors, case heat rise, noise, scores) |
| `data/presets/*.ssembl` | Six ready-made builds |
| `data/prices/history.json` | Dated price points per part and the market trend per category (v1.1) |
| `data/verified/overrides.json` | Reviewed values applied on top of the datasheet import (not shipped) |
| `data/SOURCES.md` | Where every number came from |

Every catalog record has a `price` (`usd`, `as_of`, `source`), an optional `msrp_usd`, a data-quality
tag `dq` (`verified`, `spec`, `estimate`, `unverified`) and `estimated_fields`, the list of fields
that are estimates. The app shows these in the *Data* column and widens the fps confidence range
accordingly.

## Updating prices or adding a part

1. Edit the record (or copy one and change `id`, which must be unique and kebab-case).
2. Set `price.as_of` to the date you checked the price and `price.source` to the shop or tracker.
3. If a number is your estimate, add its field name to `estimated_fields` and set `dq`.
4. Run the checks:

   ```sh
   python3 tools/validate_data.py      # schemas + cross references (sockets, chipsets, ids)
   ./build/release/src/cli/ssembl-cli validate-data
   ctest --preset release              # golden accuracy tests must still pass
   ```

The app reads `data/` at start-up, so no rebuild is needed (the build copies `data/` next to the
binaries; pass `--data path/to/data` to use your edited copy directly).

## Regenerating from the datasheet

```sh
python3 tools/xlsx_to_json.py research/ssembl_pc_parts_datasheet_dec2026.xlsx data/
```

The importer parses each tab, keeps source and quality tags, and fills fields the sheet lacks
(cooler thermal resistance, case airflow class and radiator support, PSU estimated prices, ...)
from curated tables at the top of the script. Curated values are always tagged *estimate*.

## Calibrating

`ssembl-cli calibrate --all` prints model vs reference for every GPU-bound case. After changing a
GPU's fps table or the soft-min exponent, run it and the golden tests. For mixed CPU/GPU cases add a
row to `tests/golden/golden_builds.json` with the review's numbers and source.

## Price history and trends

`data/prices/history.json` (schema `data/schema/prices.schema.json`) has two parts:

* `markets.<category>`: `monthly_pct` (expected change per month, used for forecasts and the
  *Prices in N months* scenario setting), `outlook` (`rising`, `falling`, `stable`), a `note` and a
  `source`. GPU, memory and storage drift come from the trackers cited there; update them when a new
  monthly report is out.
* `parts.<id>`: dated street prices between launch and today, each with a `source`. The launch MSRP
  (from `msrp_usd` and `release`) and the current catalog price are added automatically, so list only
  the points in between. Use `"kind": "msrp"` for a launch price of a part without `release`.

To add a month: move the part's catalog price into `history.json` as a dated point, put the new
price in the catalog, and run `python3 tools/validate_data.py`. `ssembl-cli prices <category>`
shows the result.

## Data quality (v1.0 review)

`data/verified/overrides.json` holds values checked against reviews and manufacturer pages in
December 2026 (CPU gaming indices from Tom's Hardware, Cinebench 2024 from Notebookcheck, cooler,
case, memory and PSU dimensions from spec pages, typical partner-card GPU lengths). The importer
applies it after reading the datasheet. Remaining limits:

* CPUs without a matching review keep derived gaming indices (marked *estimate*).
* GPU lengths are typical partner-card values; a specific model can be 20-40 mm longer.
* Prices move fast (late-2026 DRAM and GPU price surge); every price carries its date.

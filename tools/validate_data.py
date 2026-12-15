#!/usr/bin/env python3
"""Validate the ssembl data folder: JSON Schemas plus cross-file sanity checks.

Usage: python3 tools/validate_data.py [data_dir]   (default: data)
Exit code 0 when everything passes, 1 otherwise. Runs in CI.
"""
from __future__ import annotations

import json
import sys
from pathlib import Path

CATEGORIES = ["cpus", "gpus", "motherboards", "memory", "storage", "psus", "cases", "coolers"]


def load(p: Path):
    with p.open(encoding="utf-8") as f:
        return json.load(f)


def main(argv) -> int:
    data = Path(argv[1] if len(argv) > 1 else "data")
    errors: list[str] = []
    warnings: list[str] = []

    try:
        import jsonschema  # type: ignore
    except ImportError:
        jsonschema = None
        warnings.append("python package 'jsonschema' not installed: schema checks skipped")

    cat = {}
    for name in CATEGORIES:
        doc = load(data / "catalog" / f"{name}.json")
        cat[name] = doc["items"]
        if jsonschema:
            schema = load(data / "schema" / f"{name}.schema.json")
            v = jsonschema.Draft202012Validator(schema)
            for e in v.iter_errors(doc):
                errors.append(f"{name}: {'/'.join(map(str, e.path))}: {e.message}")
        ids = [i["id"] for i in doc["items"]]
        for i in set(ids):
            if ids.count(i) > 1:
                errors.append(f"{name}: duplicate id {i}")
        for it in doc["items"]:
            if it["price"]["usd"] <= 0:
                errors.append(f"{name}/{it['id']}: price must be > 0")
            if not it["price"].get("as_of"):
                errors.append(f"{name}/{it['id']}: price is undated")
            if (it.get("dq") or {}).get("tag") == "unverified":
                # PRD v1.0 release checklist: no Unverified data in the buildable catalog
                errors.append(f"{name}/{it['id']}: unverified data; review it in data/verified/overrides.json")

    games = load(data / "games.json")
    if jsonschema:
        for e in jsonschema.Draft202012Validator(load(data / "schema" / "games.schema.json")).iter_errors(games):
            errors.append(f"games: {e.message}")
    if not any(g["id"] == "suite" for g in games["items"]):
        errors.append("games: missing 'suite' entry")
    if len(games["items"]) < 13:
        errors.append("games: PRD FR-PERF-2 requires at least 12 titles plus the suite average")

    chipsets = {c["id"]: c for c in load(data / "catalog" / "chipsets.json")["items"]}
    for b in cat["motherboards"]:
        if b["chipset"] not in chipsets:
            errors.append(f"motherboards/{b['id']}: unknown chipset {b['chipset']}")
        elif chipsets[b["chipset"]]["socket"] != b["socket"]:
            errors.append(f"motherboards/{b['id']}: chipset socket mismatch")
    known_chips = set(chipsets) | {"H610", "B660", "Z690"}  # LGA1700 chipsets without boards in catalog
    for c in cat["cpus"]:
        for ch in c["chipsets"]:
            if ch not in known_chips:
                errors.append(f"cpus/{c['id']}: unknown chipset {ch}")
        if not (10 <= c["gaming_index"] <= 150):
            errors.append(f"cpus/{c['id']}: gaming_index out of range")
        if c["max_power_w"] < c["tdp_w"]:
            errors.append(f"cpus/{c['id']}: max_power_w < tdp_w")
    for g in cat["gpus"]:
        for res in ("1080p", "1440p", "4k"):
            if g["fps_rt"][res] > g["fps_raster"][res]:
                errors.append(f"gpus/{g['id']}: RT fps above raster fps at {res}")
        if not (g["fps_raster"]["1080p"] >= g["fps_raster"]["1440p"] >= g["fps_raster"]["4k"]):
            errors.append(f"gpus/{g['id']}: fps must fall with resolution")

    ph = data / "prices" / "history.json"
    if ph.exists():
        prices = load(ph)
        if jsonschema:
            for e in jsonschema.Draft202012Validator(load(data / "schema" / "prices.schema.json")).iter_errors(prices):
                errors.append(f"prices: {'/'.join(map(str, e.path))}: {e.message}")
        all_ids = {i["id"] for v in cat.values() for i in v}
        for pid, pts in prices.get("parts", {}).items():
            if pid not in all_ids:
                errors.append(f"prices: unknown part id {pid}")
            for pt in pts:
                if pt["date"] > prices["as_of"]:
                    errors.append(f"prices/{pid}: date {pt['date']} is after as_of")
    else:
        warnings.append("prices/history.json missing: price trends fall back to flat prices")

    for p in sorted((data / "presets").glob("*.ssembl")):
        doc = load(p)
        if jsonschema:
            for e in jsonschema.Draft202012Validator(load(data / "schema" / "build.schema.json")).iter_errors(doc):
                errors.append(f"presets/{p.name}: {e.message}")
        index = {k: {i["id"] for i in v} for k, v in cat.items()}
        slot_cat = {"cpu": "cpus", "gpu": "gpus", "motherboard": "motherboards", "cooler": "coolers",
                    "psu": "psus", "case": "cases"}
        for b in doc["builds"]:
            for slot, c in slot_cat.items():
                if b.get(slot) and b[slot] not in index[c]:
                    errors.append(f"presets/{p.name}: {b['name']}: unknown {slot} {b[slot]}")
            for m in b.get("memory", []):
                if m not in index["memory"]:
                    errors.append(f"presets/{p.name}: {b['name']}: unknown memory {m}")
            for s in b.get("storage", []):
                if s not in index["storage"]:
                    errors.append(f"presets/{p.name}: {b['name']}: unknown storage {s}")

    counts = {k: len(v) for k, v in cat.items()}
    dq = {}
    for v in cat.values():
        for it in v:
            dq[it["dq"]["tag"]] = dq.get(it["dq"]["tag"], 0) + 1
    print("parts:", ", ".join(f"{k} {n}" for k, n in counts.items()))
    print("data quality:", ", ".join(f"{k} {n}" for k, n in sorted(dq.items())))
    for w in warnings:
        print("warning:", w)
    for e in errors:
        print("error:", e)
    print("OK" if not errors else f"{len(errors)} error(s)")
    return 0 if not errors else 1


if __name__ == "__main__":
    sys.exit(main(sys.argv))

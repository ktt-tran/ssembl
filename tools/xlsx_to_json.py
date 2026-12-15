#!/usr/bin/env python3
"""Import the ssembl research datasheet (xlsx) into the JSON catalog.

Usage:
    python3 tools/xlsx_to_json.py research/ssembl_pc_parts_datasheet_dec2026.xlsx data/

The datasheet is research notes: most cells mix a value with a source tag and a
comment, e.g. "120 / 162 [S1]" or "~300-340 partner [E]". This script parses
the value, keeps the data-quality (DQ) tag, and fills fields the sheet does not
carry (thermal resistance, airflow class, radiator support, ...) from the
CURATED tables below. Every curated or estimated value is tagged "estimate" in
the record's `estimated_fields` list so the app can show its confidence.

DQ tags (record level, worst of the key fields wins):
    verified    [V], [S#], [1]..[99], measured review data
    spec        [K], [BK], [SPEC], manufacturer specification
    estimate    [E], EST, [est], derived or curated by ssembl
    unverified  U:, n/s, unknown
"""
from __future__ import annotations

import json
import re
import sys
from pathlib import Path

import openpyxl

AS_OF = "2026-12-15"
DQ_ORDER = ["verified", "spec", "estimate", "unverified"]

# ---------------------------------------------------------------- helpers ---

NUM_RE = re.compile(r"-?\d[\d,]*\.?\d*")


def s(v) -> str:
    return "" if v is None else str(v).strip()


def nums(v) -> list[float]:
    out = []
    for m in NUM_RE.findall(s(v).replace("–", "-").replace("—", "-")):
        m = m.replace(",", "")
        if m in ("-", ""):
            continue
        try:
            out.append(abs(float(m)))
        except ValueError:
            pass
    return out


def num(v, mode: str = "first", default=None):
    """First number in a cell. mode: first | max | mid (midpoint of a range)."""
    if isinstance(v, (int, float)):
        return float(v)
    txt = s(v)
    if not txt or txt.lower().startswith(("n/s", "n/a", "?", "—", "-")) and not nums(txt):
        return default
    ns = nums(txt)
    if not ns:
        return default
    if mode == "max":
        # only consider the leading range "a-b"
        m = re.match(r"\D*?(\d[\d,.]*)\s*[-–]\s*(\d[\d,.]*)", txt)
        if m:
            return max(float(m.group(1).replace(",", "")), float(m.group(2).replace(",", "")))
        return ns[0]
    if mode == "mid":
        m = re.match(r"\D*?(\d[\d,.]*)\s*[-–]\s*(\d[\d,.]*)", txt)
        if m:
            a, b = float(m.group(1).replace(",", "")), float(m.group(2).replace(",", ""))
            return round((a + b) / 2, 2)
        return ns[0]
    return ns[0]


def dq_of(v) -> str:
    txt = s(v)
    low = txt.lower()
    if not txt or low.startswith(("n/s", "u:", "u ", "?")) or low == "u" or "unverified" in low:
        return "unverified"
    if "[e]" in low or "est" in low or "~" in txt or "(e)" in low:
        return "estimate"
    if "[k]" in low or "[bk]" in low or "[spec]" in low or "†" in txt:
        return "spec"
    return "verified"


def worst(*tags: str) -> str:
    return max(tags, key=DQ_ORDER.index) if tags else "verified"


def slug(*parts: str) -> str:
    t = "-".join(p for p in parts if p)
    t = t.lower().replace("+", "plus").replace("&", "and")
    t = re.sub(r"\(.*?\)", "", t)
    t = re.sub(r"[^a-z0-9]+", "-", t)
    return t.strip("-")


def date_in(v, default=AS_OF) -> str:
    txt = s(v)
    m = re.search(r"(20\d\d)-(\d\d)-(\d\d)", txt)
    if m:
        return m.group(0)
    months = {m: i for i, m in enumerate(
        ["jan", "feb", "mar", "apr", "may", "jun", "jul", "aug", "sep", "oct", "nov", "dec"], 1)}
    m = re.search(r"([A-Za-z]{3})[a-z]*\.?\s+(\d{1,2})?,?\s*(20\d\d)", txt)
    if m and m.group(1).lower() in months:
        day = int(m.group(2)) if m.group(2) else 1
        return f"{m.group(3)}-{months[m.group(1).lower()]:02d}-{day:02d}"
    return default


def rows(ws):
    it = ws.iter_rows(values_only=True)
    header = [s(h) for h in next(it)]
    for r in it:
        if all(c is None for c in r):
            continue
        yield dict(zip(header, r))


class Rec(dict):
    """A catalog record that tracks its DQ tags."""

    def __init__(self, **kw):
        super().__init__(**kw)
        self._tags: list[str] = []
        self["estimated_fields"] = []

    def put(self, field, value, src=None, tag=None):
        self[field] = value
        t = tag or (dq_of(src) if src is not None else "verified")
        if value is None:
            t = "unverified"
        self._tags.append(t)
        if t in ("estimate", "unverified") and field not in self["estimated_fields"]:
            self["estimated_fields"].append(field)
        return value

    def est(self, field, value):
        return self.put(field, value, tag="estimate")

    def finish(self, note=""):
        self["dq"] = {"tag": worst(*self._tags) if self._tags else "verified", "note": note}
        if not self["estimated_fields"]:
            del self["estimated_fields"]
        return dict(self)


def price(usd, as_of=AS_OF, source="", tag=None):
    return {"usd": round(float(usd), 2), "as_of": as_of, "source": source}


# ------------------------------------------------------------------ CPUs ---

AMD_AM5_CHIPSETS = ["A620", "B840", "B650", "B650E", "B850", "X670", "X670E", "X870", "X870E"]
AMD_OLD_AM5 = ["A620", "B650", "B650E", "X670", "X670E"]   # pre-Ryzen 9000 BIOS on early boards
LGA1700_CHIPSETS = ["H610", "B660", "B760", "Z690", "Z790"]
LGA1851_CHIPSETS = ["H810", "B860", "Z890"]

# family -> (k_family, tjmax). k_family scales the cooler's thermal resistance for
# the CPU's heat density (calibrated in docs/models.md).
CPU_FAMILY = {
    "zen5x3d": (1.00, 95), "zen5x3d2": (1.00, 95), "zen5": (1.55, 95), "zen5-dual": (1.25, 95),
    "zen4x3d": (1.60, 89), "zen4": (1.55, 95), "zen4apu": (1.45, 95),
    "arrowlake": (1.05, 105), "raptorlake": (1.10, 100), "alderlake": (1.10, 100),
}


def cpu_family(model: str, arch: str, cores: int) -> str:
    a = arch.lower()
    if "zen 5" in a:
        if "2x 3d" in a:
            return "zen5x3d2"
        if "x3d" in a:
            return "zen5x3d"
        return "zen5-dual" if cores > 8 else "zen5"
    if "zen 4" in a:
        if "apu" in a:
            return "zen4apu"
        return "zen4x3d" if "x3d" in a else "zen4"
    if "arrow" in a:
        return "arrowlake"
    if "raptor" in a:
        return "raptorlake"
    return "alderlake"


def parse_chipsets(txt: str, socket: str, prev: list[str]) -> list[str]:
    if txt.lower().startswith("as above"):
        return prev
    if socket == "AM5":
        return list(AMD_AM5_CHIPSETS)
    found = re.findall(r"\b([HBZ]\d{3})\b", txt)
    out = []
    for c in found:
        if c not in out:
            out.append(c)
    return out


def import_cpus(wb):
    out, upcoming, prev_chip, prev_bios = [], [], [], ""
    for r in rows(wb["CPUs"]):
        brand, model = s(r["Brand"]), s(r["Model"])
        if brand == "Rumor":
            upcoming.append({"category": "cpu", "name": model, "socket": s(r["Socket"]),
                             "status": s(r["Launch"]), "notes": s(r["Compatible chipsets"])})
            continue
        rec = Rec(id=slug(brand, model.split(" / ")[0]), brand=brand, model=model)
        arch = s(r["Arch"])
        rec["arch"] = arch
        rec["socket"] = s(r["Socket"])
        ct = s(r["Cores/Threads (P+E)"])
        c, t = (int(x) for x in re.match(r"(\d+)/(\d+)", ct).groups())
        rec.put("cores", c, ct)
        rec.put("threads", t, ct)
        pe = re.search(r"(\d+)P(?:\+(\d+)E)?", ct)
        rec["p_cores"] = int(pe.group(1)) if pe else c
        rec["e_cores"] = int(pe.group(2) or 0) if pe else 0
        clk = s(r["Base/Boost GHz"])
        cl = nums(clk)
        rec.put("base_ghz", cl[0], clk)
        rec.put("boost_ghz", cl[1] if len(cl) > 1 else cl[0], clk)
        rec.put("l3_mb", num(r["L3 MB"]), r["L3 MB"])
        pw = s(r["TDP / Max power W"])
        pn = nums(pw)
        rec.put("tdp_w", pn[0], pw)
        rec.put("max_power_w", pn[1] if len(pn) > 1 else pn[0], pw)
        rec.put("gaming_power_w", num(r["Game W"], "mid"), r["Game W"])
        rec.put("load_power_w", num(r["Load W"], "mid"), r["Load W"])
        ig = s(r["iGPU"]).lower()
        # "None (F)" etc.; combined K/KF rows describe the K variant (the id uses it)
        has_igpu = not ig.startswith("none")
        rec["igpu"] = has_igpu
        mem = s(r["Memory (official)"])
        rec["mem_types"] = ["DDR5", "DDR4"] if "DDR4" in mem else ["DDR5"]
        mm = re.search(r"DDR5-(\d{4})", mem)
        rec.put("mem_official_mts", int(mm.group(1)) if mm else 5600, mem)
        rec["cudimm"] = "CUDIMM" in mem
        pcie = s(r["PCIe (CPU)"])
        rec["pcie_gen"] = 4 if pcie.startswith("4") else 5
        rec["gpu_lanes"] = 8 if "x8" in pcie else 16
        rec["cooler_included"] = s(r["Box cooler"]).upper().startswith("Y")
        if rec["cooler_included"]:
            rec["box_cooler"] = "laminar-rm1" if "Laminar" in s(r["Box cooler"]) or brand == "Intel" \
                else ("wraith-spire" if "Spire" in s(r["Box cooler"]) else "wraith-stealth")
        rec.put("msrp_usd", num(r["MSRP USD"], "mid"), r["MSRP USD"])
        sp = s(r["Street USD (date)"])
        rec.put("price", price(num(sp), date_in(sp), "datasheet CPUs tab"), sp)
        rec.put("gaming_index", num(r["Gaming idx (9800X3D=100)"]), r["Gaming idx (9800X3D=100)"])
        rec.put("st_score", num(r["CB24 1T"]), r["CB24 1T"])
        rec.put("mt_score", num(r["CB24 nT"]), r["CB24 nT"])
        fam = cpu_family(model, arch, c)
        rec["family"] = fam
        rec["x3d"] = "x3d" in fam
        k, tj = CPU_FAMILY[fam]
        rec.est("thermal_k", k)
        rec.put("tjmax_c", tj, tag="spec")
        chips = parse_chipsets(s(r["Compatible chipsets"]), rec["socket"], prev_chip)
        prev_chip = chips
        rec["chipsets"] = chips
        bios = s(r["BIOS caveat"])
        if bios.lower().startswith("as above"):
            bios = prev_bios
        prev_bios = bios
        rec["bios_note"] = "" if bios in ("—", "") else bios
        # chipsets whose early boards need a BIOS update for this CPU (CMP-02)
        if rec["socket"] == "AM5" and fam.startswith("zen5"):
            rec["bios_update_chipsets"] = AMD_OLD_AM5
        elif "Plus" in model:
            rec["bios_update_chipsets"] = LGA1851_CHIPSETS
        else:
            rec["bios_update_chipsets"] = []
        rec["eps_required"] = 1
        rec["release"] = s(r["Launch"]).split(" ")[0]
        out.append(rec.finish())
    return out, upcoming


# ------------------------------------------------------------------ GPUs ---

GPU_STREET_ESTIMATE = {  # legacy cards without a Nov 2026 street price (EOL, scarce)
    "GeForce RTX 4090": 2899, "GeForce RTX 4070 Super": 749, "GeForce RTX 4070": 649,
    "GeForce RTX 4060 Ti 8GB": 449, "GeForce RTX 4060": 349, "Radeon RX 7900 XTX": 1099,
    "Radeon RX 7900 XT": 849, "Radeon RX 7800 XT": 599, "Radeon RX 7700 XT": 479, "Radeon RX 7600": 299,
}


def gpu_key(name: str) -> str:
    n = re.sub(r"\(.*?\)", "", name).replace("GeForce ", "").replace("Radeon ", "")
    n = n.replace("[E]", "")
    return re.sub(r"\s+", " ", n).strip().lower()


def import_gpus(wb):
    prices = {gpu_key(s(r["Model"])): r for r in rows(wb["GPU_Prices"])}
    raster = {gpu_key(s(r["Model"])): r for r in rows(wb["GPU_FPS_Raster"])}
    rt = {gpu_key(s(r["Model"])): r for r in rows(wb["GPU_FPS_RayTracing"])}
    out, upcoming = [], []
    for r in rows(wb["GPUs"]):
        brand, model, status = s(r["Brand"]), s(r["Model"]), s(r["Status"])
        if "RUMOR" in status.upper() or "workstation" in model.lower():
            upcoming.append({"category": "gpu", "name": model, "status": status,
                             "notes": s(r["VRAM_GB"])})
            continue
        clean = re.sub(r"\s*\(legacy\)", "", model)
        rec = Rec(id=slug(clean.replace("GeForce ", "").replace("Radeon ", "").replace("Arc ", "arc ")),
                  brand=brand, model=clean)
        rec["arch"] = s(r["Arch"])
        rec["legacy"] = "legacy" in model
        rec.put("vram_gb", num(r["VRAM_GB"]), r["VRAM_GB"])
        rec["vram_type"] = s(r["VRAM_Type"])
        rec.put("bus_bits", num(r["Bus_bit"]), r["Bus_bit"])
        rec.put("tgp_w", num(r["TGP_W"]), r["TGP_W"])
        pc = s(r["Power_Conn"])
        if "12V-2x6" in pc or "16-pin" in pc:
            rec["power_connectors"] = {"12v2x6": 1, "pcie8": 0}
        else:
            m = re.match(r"(\d)x 8-pin", pc)
            rec["power_connectors"] = {"12v2x6": 0, "pcie8": int(m.group(1)) if m else 1}
        rec.put("psu_rec_w", num(r["PSU_W"], "max"), r["PSU_W"])
        pcie = s(r["PCIe"])
        rec["pcie_gen"] = int(num(pcie))
        rec["pcie_lanes"] = 8 if "x8" in pcie else 16
        rec.put("length_mm", num(r["Length_mm"], "max"), r["Length_mm"])
        rec.put("slots", num(r["Slots"], "max"), r["Slots"])
        uf = s(r["Upscale_FG"])
        if "DLSS" in uf:
            rec["upscaler"] = "DLSS 4.5"
            rec["frame_gen_max"] = 6 if "6x" in uf else (4 if "MFG" in uf else 2)
        elif "FSR 4" in uf:
            rec["upscaler"], rec["frame_gen_max"] = "FSR 4", 2
        elif "FSR 3" in uf:
            rec["upscaler"], rec["frame_gen_max"] = "FSR 3.1", 2
        else:
            rec["upscaler"], rec["frame_gen_max"] = "XeSS 2", 2
        rec.put("msrp_usd", num(r["MSRP_USD"]), r["MSRP_USD"])
        rec["release"] = s(r["Launch"]).split(" ")[0]
        k = gpu_key(clean)
        if k in prices:
            rec.put("price", price(num(prices[k]["Lowest_US_Nov17_2026 [5]"]), "2026-11-17",
                                   "lowest US listing, datasheet GPU_Prices"))
        else:
            rec.est("price", price(GPU_STREET_ESTIMATE[clean], AS_OF, "ssembl estimate (EOL card)"))
        rf = raster.get(k)
        if rf is None:
            raise SystemExit(f"no raster fps for {clean}")
        rec.put("fps_raster", {"1080p": num(rf["FPS_1080p"]), "1440p": num(rf["FPS_1440p"]),
                               "4k": num(rf["FPS_4K"])}, rf["FPS_1080p"])
        tf = rt.get(k)
        if tf is not None:
            rec.put("fps_rt", {"1080p": num(tf["RT_FPS_1080p"]), "1440p": num(tf["RT_FPS_1440p"]),
                               "4k": num(tf["RT_FPS_4K"])})
        else:
            # derive RT from the closest architecture sibling (RX 9070) scaled by raster ratio
            sib_r, sib_t = raster["rx 9070"], rt["rx 9070"]
            rec.est("fps_rt", {res: round(num(rf[f"FPS_{c}"]) * num(sib_t[f"RT_FPS_{c}"]) / num(sib_r[f"FPS_{c}"]), 1)
                               for res, c in (("1080p", "1080p"), ("1440p", "1440p"), ("4k", "4K"))})
        out.append(rec.finish())
    return out, upcoming


# -------------------------------------------------------------- chipsets ---

def import_chipsets(wb):
    out, upcoming = [], []
    for r in rows(wb["Chipsets"]):
        name = s(r["Chipset"])
        if not re.match(r"^[ABHXZ]\d{3}E?$", name):
            if "900-series" in name:
                upcoming.append({"category": "chipset", "name": name, "socket": s(r["Socket"]),
                                 "status": s(r["Status Dec 2026"])})
            continue
        gpu = s(r["PCIe 5.0 GPU slot"]).lower()
        m2 = s(r["PCIe 5.0 M.2 (CPU)"]).lower()
        out.append({
            "id": name, "socket": s(r["Socket"]), "status": s(r["Status Dec 2026"]),
            "cpu_oc": s(r["CPU OC"]).lower().startswith("yes"),
            "mem_oc": not s(r["Memory OC (EXPO/XMP)"]).lower().startswith("no"),
            "gpu_pcie_gen": 3 if "3.0" in gpu else (4 if gpu.startswith(("no", "optional", "varies")) else 5),
            "m2_gen5": m2.startswith(("yes", "required", "optional", "some")),
            "max_dimm_slots": 2 if name == "H810" else 4,
        })
    return out, upcoming


# ---------------------------------------------------------- motherboards ---

def ff(txt: str) -> str:
    t = txt.lower()
    if "e-atx" in t:
        return "E-ATX"
    if "micro" in t or "matx" in t:
        return "mATX"
    if "itx" in t:
        return "ITX"
    return "ATX"


BOARD_EST_PRICE = {"Gigabyte Z790 Aorus Xtreme": 649.0}


def import_boards(wb, chipsets):
    chip = {c["id"]: c for c in chipsets}
    out = []
    for r in rows(wb["Motherboards"]):
        model = s(r["Model"])
        rec = Rec(id=slug(model), brand=model.split(" ")[0], model=model)
        rec["socket"] = s(r["Socket"])
        rec["chipset"] = re.match(r"[A-Z]\d{3}E?", s(r["Chipset"])).group(0)
        rec["form_factor"] = ff(s(r["Form factor"]))
        rec["back_connect"] = "stealth" in model.lower()
        rec.put("dimm_slots", int(num(r["DIMM slots"])), r["DIMM slots"])
        rec["mem_type"] = "DDR5"
        rec.put("max_mem_gb", int(num(r["Max RAM (GB)"])), r["Max RAM (GB)"])
        rec.put("max_mem_mts", int(num(r["Max rated DDR5 (MT/s)"])), r["Max rated DDR5 (MT/s)"])
        m2 = num(r["M.2 total"])
        if m2 is None:
            rec.est("m2_slots", {"E-ATX": 5, "ATX": 4, "mATX": 3, "ITX": 2}[rec["form_factor"]])
        else:
            rec.put("m2_slots", int(m2), r["M.2 total"])
        g5 = s(r["M.2 Gen5"]).lower()
        rec["m2_gen5"] = 1 if g5.startswith("yes") else int(num(g5, default=0))
        x16 = num(r["x16 slot PCIe ver"])
        if x16 is None:
            rec.est("pcie_x16_gen", chip[rec["chipset"]]["gpu_pcie_gen"] if chip[rec["chipset"]]["gpu_pcie_gen"] == 5 else 5)
        else:
            rec.put("pcie_x16_gen", int(x16), r["x16 slot PCIe ver"])
        rec["wifi"] = s(r["Wi-Fi"]) if s(r["Wi-Fi"]) not in ("n/s", "") else "Unknown"
        rec.est("eps_connectors", 2)
        sp = s(r["Street price USD"])
        if num(sp) is None:
            rec.est("price", price(BOARD_EST_PRICE[model], AS_OF, "ssembl estimate"))
        else:
            rec.put("price", price(num(sp), "2026-11-15", "datasheet Motherboards tab"), sp)
        out.append(rec.finish())
    for r in rows(wb["Motherboards_Budget_ITX"]):
        model = s(r["Model"])
        rec = Rec(id=slug(model), brand=model.split(" ")[0], model=model)
        rec["socket"] = s(r["Socket"])
        rec["chipset"] = s(r["Chipset"])
        rec["form_factor"] = ff(s(r["Form factor"]))
        rec["back_connect"] = False
        rec.put("dimm_slots", int(num(r["DIMM slots"])), r["DIMM slots"])
        rec["mem_type"] = "DDR5"
        slots = rec["dimm_slots"]
        rec.est("max_mem_gb", 128 if slots == 2 else 256)
        rec.est("max_mem_mts", 6400 if rec["chipset"] in ("A620", "B840", "H810") else 8000)
        rec.put("m2_slots", int(num(r["M.2 total"])), r["M.2 total"])
        c = chip[rec["chipset"]]
        rec.est("m2_gen5", 1 if c["m2_gen5"] else 0)
        rec.est("pcie_x16_gen", c["gpu_pcie_gen"])
        rec["wifi"] = s(r["Wi-Fi"])
        rec.est("eps_connectors", 1 if rec["chipset"] in ("A620", "B840", "H810") else 2)
        rec.est("price", price(num(r["Price USD [EST]"], "mid"), "2026-11-15", "datasheet range midpoint"))
        out.append(rec.finish())
    return out


# ---------------------------------------------------------------- memory ---

def import_memory(wb):
    us, eu = [], []
    for r in rows(wb["RAM_Kits_US"]):
        model = s(r["Brand / model"])
        cap = int(num(r["Capacity GB"]))
        cfg = s(r["Config"])
        m = re.search(r"(\d)x(\d+)", cfg)
        rec = Rec(id=slug(model, f"{cap}gb"), brand=model.split(" ")[0], model=model)
        rec["type"] = "DDR5"
        rec.put("capacity_gb", cap)
        if m:
            rec.put("modules", int(m.group(1)), cfg)
        else:
            rec.est("modules", 2)
        rec["module_gb"] = cap // rec["modules"]
        spd = num(r["Speed MT/s"])
        if spd is None:
            rec.put("speed_mts", 6000, tag="unverified")
        else:
            rec.put("speed_mts", int(spd))
        rec.put("cas", int(num(r["CAS"])))
        v = num(r["Voltage"])
        rec.put("voltage", v if v else 1.35, r["Voltage"] if v else "n/s")
        prof = s(r["Profile"])
        rec["profiles"] = [p for p in ("EXPO", "XMP") if p in prof] or ["XMP", "EXPO"]
        rgb = s(r["RGB"]).lower().startswith("y")
        rec["rgb"] = rgb
        rec.est("height_mm", 44 if rgb else 35)
        rec["cudimm"] = False
        dp = s(r["Deal price USD"])
        rec.put("price", price(num(dp), "2026-11-15", s(r["Retailer"])), dp)
        reg = num(r["Regular price USD"])
        if reg:
            rec["regular_price_usd"] = reg
        out_note = "speed not published" if spd is None else ""
        us.append(rec.finish(out_note))
    for r in rows(wb["RAM_Kits_EU"]):
        model = s(r["Brand / model (part no.)"])
        cap = int(num(r["Capacity GB"]))
        mo = re.search(r"(\d)x(\d+)", s(r["Config"]))
        eu.append({"id": slug(model, f"{cap}gb", "eu"), "brand": model.split(" ")[0], "model": model,
                   "type": "DDR5", "capacity_gb": cap, "modules": int(mo.group(1)),
                   "module_gb": int(mo.group(2)), "speed_mts": int(num(r["Speed"])), "cas": int(num(r["CAS"])),
                   "rgb": s(r["RGB"]).lower().startswith("y"), "price_eur": num(r["Price EUR"]),
                   "dq": {"tag": "verified", "note": "EU price; not used in v1 (USD only)"}})
    return us, eu


# --------------------------------------------------------------- storage ---

STORAGE_SKUS = [  # (ssd model, capacity TB, price, date, source, dq, note)
    ("9100 Pro", 1, 229, "2026-12-09", "Amazon", "verified", ""),
    ("9100 Pro", 2, 407.30, "2026-10-22", "Amazon", "verified", ""),
    ("9100 Pro", 8, 2255.99, "2026-11-15", "Amazon sale", "verified", ""),
    ("990 Pro", 2, 379.74, "2026-11-15", "Tom's deal box", "verified", ""),
    ("990 Pro", 4, 699.99, "2026-11-15", "Tom's deal box", "verified", ""),
    ("990 EVO Plus", 1, 237, "2026-10-15", "listing", "verified", ""),
    ("990 EVO Plus", 2, 366.50, "2026-10-22", "listing", "verified", ""),
    ("990 (non-Pro, 2026)", 2, 329.99, "2026-10-22", "Amazon", "verified", ""),
    ("WD_Black SN850X", 2, 367.08, "2026-11-15", "Tom's deal box", "verified", ""),
    ("WD_Black SN7100", 2, 149.99, "2026-11-15", "Tom's deal box", "verified", ""),
    ("WD_Black SN8100", 1, 263, "2026-11-15", "Tom's deal box", "unverified", "capacity not stated with price"),
    ("Optimus GX Pro 8100 (SN8100 rebrand)", 8, 2049.99, "2026-11-15", "Tom's deal box", "verified", ""),
    ("T710", 2, 262.95, "2026-10-15", "deal box", "verified", ""),
    ("FURY Renegade G5", 2, 419.00, AS_OF, "ssembl estimate (1.75x pre-surge MSRP)", "estimate", ""),
    ("NM1090 Pro", 4, 359.79, "2026-11-15", "Tom's deal box", "verified", ""),
    ("NM790", 2, 254.72, "2026-11-15", "Tom's deal box", "unverified", "capacity not stated with price"),
    ("P310 (2280)", 1, 144, "2026-10-15", "market average 1TB Gen4", "estimate", ""),
    ("NV3 (2280)", 1, 139, "2026-10-15", "market average 1TB Gen4", "estimate", ""),
    ("WD Blue SN5100", 1, 135, "2026-10-15", "market average 1TB Gen4", "estimate", ""),
    ("MP700 Pro XT", 2, 449, AS_OF, "ssembl estimate", "estimate", ""),
    ("870 EVO", 1, 159, AS_OF, "ssembl estimate", "estimate", ""),
]
HDDS = [  # brand, model, TB, price, date
    ("Seagate", "IronWolf", 4, 99, "2026-01-16"),
    ("Seagate", "IronWolf", 8, 199, "2026-01-16"),
    ("WD", "Red Plus", 8, 175, "2026-01-16"),
    ("Seagate", "BarraCuda", 24, 499, "2026-01-16"),
]


def import_storage(wb):
    ssd = {s(r["Model"]): r for r in rows(wb["Storage_SSD"])}
    out = []
    for model, tb, p, d, src, tag, note in STORAGE_SKUS:
        r = ssd[model]
        name = re.sub(r"\s*\(.*?\)", "", model)
        bw = s(r["Brand"]).split(" ")[0]
        rec = Rec(id=slug(bw if not name.lower().startswith(bw.lower()) else "", name, f"{tb}tb"),
                  brand=s(r["Brand"]),
                  model=f"{name} {tb}TB")
        itf = s(r["Interface"])
        rec["interface"] = "pcie5" if "5.0 x4" in itf else ("sata" if "SATA" in itf else "pcie4")
        rec["form_factor"] = "2.5in" if "2.5" in s(r["Form_Factor"]) else "m2"
        rec.put("capacity_gb", tb * 1000, tag=tag if tag == "unverified" else "verified")
        rec.put("seq_read_mbps", num(r["Seq_Read_MBps"]), r["Seq_Read_MBps"])
        rec.put("seq_write_mbps", num(r["Seq_Write_MBps"]), r["Seq_Write_MBps"])
        dram = s(r["DRAM"]).lower()
        rec["dram"] = not ("none" in dram or "hmb" in dram)
        tbw = num(r["TBW_TB"])
        rec.put("tbw", tbw, r["TBW_TB"]) if tbw else None
        rec["heatsink"] = s(r["Heatsink_Need"]).split(" ")[0].lower()
        rec.put("price", price(p, d, src), tag=tag)
        out.append(rec.finish(note))
    for brand, model, tb, p, d in HDDS:
        rec = Rec(id=slug(brand, model, f"{tb}tb"), brand=brand, model=f"{model} {tb}TB")
        rec.update(interface="hdd", form_factor="3.5in", capacity_gb=tb * 1000, seq_read_mbps=260,
                   seq_write_mbps=250, dram=True, heatsink="no")
        rec.est("seq_read_mbps", 260)
        rec.put("price", price(p, d, "US spot check"))
        out.append(rec.finish())
    return out


# ------------------------------------------------------------------ PSUs ---

PSU_EST_PRICE = {"Hela 850R Platinum": 149, "RM850x (2024)": 129, "MAG A1000GL": 149,
                 "Steel Legend SL-1000GW": 139, "PlatiGemini 1200W": 249, "Vertex GX-1200": 229,
                 "HX1500i": 349, "AX1600i": 549}


def import_psus(wb):
    out = []
    for r in rows(wb["PSUs"]):
        brand, model = s(r["Brand"]), s(r["Model"])
        rec = Rec(id=slug(brand, model), brand=brand, model=model)
        w = int(num(r["Wattage_W"]))
        rec.put("wattage_w", w)
        rec["efficiency"] = s(r["80Plus"]).split(" ")[0] if s(r["80Plus"]) != "n/s" else \
            s(r["Cybenetics"]).split(" ")[0]
        rec["cybenetics"] = s(r["Cybenetics"]).split(" ")[0] if s(r["Cybenetics"]) != "n/s" else ""
        av = s(r["ATX_Version"])
        if av.startswith("not"):
            rec.put("atx_version", 2.4, tag="spec")
        elif "n/s" in av:
            rec.put("atx_version", 3.0, tag="unverified")
        else:
            rec.put("atx_version", num(av), av)
        n = s(r["Native_12V2x6_Count"])
        if n == "n/s":
            rec.est("native_12v2x6", 1 if rec["atx_version"] >= 3.0 else 0)
        else:
            rec.put("native_12v2x6", int(num(n)), n)
        rec.est("pcie8_count", 4 if w >= 850 else 3 if w >= 750 else 2)
        if "4x PCIe 8-pin" in n:
            rec.put("pcie8_count", 4)
        rec.est("eps_count", 2)
        rec["modular"] = s(r["Modularity"]).split(" ")[0].lower()
        fft = s(r["Form_Factor"])
        rec["form_factor"] = "SFX-L" if "SFX-L" in fft else ("SFX" if "SFX" in fft else "ATX")
        ln = re.search(r"(\d{3}) mm", fft)
        if ln:
            rec.put("length_mm", int(ln.group(1)))
        else:
            rec.est("length_mm", {"ATX": 160, "SFX": 100, "SFX-L": 125}[rec["form_factor"]] + (20 if w >= 1300 else 0))
        wy = num(r["Warranty_yr"])
        rec["warranty_years"] = int(wy) if wy else None
        p = s(r["Price_USD"])
        if num(p) is None:
            rec.est("price", price(PSU_EST_PRICE[model], AS_OF, "ssembl estimate"))
        else:
            rec.put("price", price(num(p), date_in(r["Price_Date"], "2026-06-15"), "datasheet PSUs tab"), p)
        rec["tier"] = s(r["Tier (non-SPL)"]).split(" ")[0] if s(r["Tier (non-SPL)"]) != "n/s" else ""
        out.append(rec.finish())
    return out


# ----------------------------------------------------------------- cases ---

# Curated fields the Cases tab does not carry in a parseable way.
# mb, top, front, side (largest radiator mm), fans, airflow (1..5), psu types,
# expansion slots, est. defaults for n/s clearances, est. price.
CASES = {
    "Lian Li Lancool 217": dict(mb=["E-ATX", "ATX", "mATX", "ITX"], top=360, front=0, side=0, fans=5, air=5),
    "Lian Li Lancool 207 Digital": dict(mb=["ATX", "mATX", "ITX"], top=360, front=360, side=0, fans=4, air=4,
                                        cooler=170, psu_len=200),
    "Fractal Design North": dict(mb=["ATX", "mATX", "ITX"], top=280, front=360, side=0, fans=2, air=4,
                                 cooler=170, psu_len=255),
    "Fractal Design Meshify 2": dict(mb=["E-ATX", "ATX", "mATX", "ITX"], top=360, front=360, side=0, fans=3, air=5,
                                     cooler=185, psu_len=250, price=159.99),
    "Fractal Design Summit": dict(mb=["E-ATX", "ATX", "mATX", "ITX"], top=360, front=360, side=0, fans=3, air=4,
                                  psu_len=200),
    "Fractal Design Terra": dict(mb=["ITX"], top=0, front=0, side=0, fans=0, air=2, cooler=65, psu=["SFX", "SFX-L"],
                                 slots=3, psu_len=130),
    "NZXT H5 Flow (2024)": dict(mb=["E-ATX", "ATX", "mATX", "ITX"], top=240, front=360, side=0, fans=2, air=3,
                                price=94.99),
    "NZXT H7 Flow": dict(mb=["E-ATX", "ATX", "mATX", "ITX"], top=360, front=420, side=0, fans=3, air=4, psu_len=200),
    "NZXT H9 Flow (2025)": dict(mb=["E-ATX", "ATX", "mATX", "ITX"], top=420, front=0, side=420, fans=4, air=4,
                                cooler=165, psu_len=200),
    "Corsair FRAME 4000D RS ARGB": dict(mb=["ATX", "mATX", "ITX"], top=360, front=360, side=360, fans=3, air=4),
    "Corsair 4000D Airflow": dict(mb=["E-ATX", "ATX", "mATX", "ITX"], top=360, front=360, side=0, fans=2, air=4),
    "Corsair 2500D Airflow": dict(mb=["mATX", "ITX"], top=360, front=0, side=360, fans=0, air=3, cooler=180,
                                  slots=5, psu_len=200),
    "Phanteks XT Pro Ultra": dict(mb=["E-ATX", "ATX", "mATX", "ITX"], top=360, front=360, side=0, fans=4, air=4,
                                  cooler=184, psu_len=200),
    "Montech TG3": dict(mb=["ATX", "mATX", "ITX"], top=360, front=0, side=240, fans=4, air=3, psu_len=200),
    "Montech AIR 903 MAX": dict(mb=["E-ATX", "ATX", "mATX", "ITX"], top=360, front=360, side=0, fans=4, air=4),
    "Cooler Master HAF II 500": dict(mb=["E-ATX", "ATX", "mATX", "ITX"], top=360, front=360, side=0, fans=3, air=5,
                                     psu_len=200),
    "Cooler Master Cosmos Alpha": dict(mb=["E-ATX", "ATX", "mATX", "ITX"], top=420, front=420, side=360, fans=3,
                                       air=4, cooler=190, psu_len=250),
    "Hyte X50": dict(mb=["E-ATX", "ATX", "mATX", "ITX"], top=0, front=0, side=360, fans=0, air=2, cooler=175,
                     psu_len=200),
    "Hyte Y70": dict(mb=["E-ATX", "ATX", "mATX", "ITX"], top=360, front=0, side=360, fans=0, air=3, psu_len=200,
                     price=199.99),
    "Lian Li O11 Vision": dict(mb=["E-ATX", "ATX", "mATX", "ITX"], top=360, front=0, side=360, fans=0, air=3,
                               psu_len=200, price=119.99),
    "Cooler Master NR200P (V2)": dict(mb=["ITX"], top=280, front=0, side=280, fans=2, air=3, psu=["SFX", "SFX-L"],
                                      slots=3, psu_len=130, price=109.99),
}


def import_cases(wb):
    out = []
    for r in rows(wb["Cases"]):
        name = s(r["Case"])
        cur = CASES[name]
        status = s(r["Data_status"])
        rec = Rec(id=slug(name), brand=" ".join(name.split(" ")[:2]) if name.startswith(("Lian Li", "Fractal", "Cooler Master")) else name.split(" ")[0],
                  model=name)
        rec["type"] = s(r["Form_factor"])
        rec.est("mb_support", cur["mb"]) if dq_of(r["MB_support"]) != "verified" else rec.put("mb_support", cur["mb"])
        bc = s(r["Back_connect"]).lower()
        rec["back_connect"] = bc.startswith("yes")
        g = s(r["Max_GPU_mm"])
        if "stock front fans" in g:  # FRAME 4000D: 430 (405 with stock front fans)
            rec.put("max_gpu_mm", 405, g)
        else:
            rec.put("max_gpu_mm", num(g), g)
        gr = num(r["Max_GPU_w_front_rad_mm"])
        if gr:
            rec.put("max_gpu_front_rad_mm", gr, r["Max_GPU_w_front_rad_mm"])
        c = s(r["Max_cooler_mm"])
        cv = None if c.lower().startswith(("n/s", "cramped")) else num(c)
        if cv is None:
            rec.est("max_cooler_mm", cur.get("cooler", 165))
        else:
            rec.put("max_cooler_mm", cv, c)
        rec.put("rad_top_mm", cur["top"], tag="estimate" if "n/s" in s(r["Rad_top"]) or "U" in s(r["Rad_top"]) else "verified")
        rec.put("rad_front_mm", cur["front"], tag="estimate" if "n/s" in s(r["Rad_front"]) else "verified")
        rec.put("rad_side_mm", cur["side"], tag="estimate")
        rec["fans_included"] = cur["fans"]
        rec.est("airflow", cur["air"])
        rec["psu_types"] = cur.get("psu", ["ATX", "SFX", "SFX-L"])
        pl = num(r["PSU_max_mm"])
        if pl is None or s(r["PSU_max_mm"]).startswith("U"):
            rec.est("psu_max_mm", cur.get("psu_len", 200))
        else:
            rec.put("psu_max_mm", pl, r["PSU_max_mm"])
        rec["expansion_slots"] = cur.get("slots", 7)
        p = s(r["Price_USD"])
        if num(p) is None or p.startswith("U"):
            rec.est("price", price(cur.get("price", num(p, "mid") or 99.99), AS_OF, "ssembl estimate"))
        else:
            rec.put("price", price(num(p, "mid"), "2026-11-15", "datasheet Cases tab"), p)
        rec["notes"] = s(r["Thermal_note"]) if s(r["Thermal_note"]) not in ("n/s", "—") else ""
        tag = "unverified" if status.startswith("U") else None
        if tag:
            rec._tags.append(tag)
        out.append(rec.finish(status))
    return out


# --------------------------------------------------------------- coolers ---

# type, height (air) / radiator mm (AIO), rad+fan thickness, fan count, R_th
# (degC/W, Intel-normalised, see docs/models.md), max noise dBA, RAM clearance.
COOLERS = {
    "Thermalright Peerless Assassin 120 SE": ("air", 155, 0, 2, 0.30, 34.5, None),
    "Thermalright Phantom Spirit 120 (SE/EVO)": ("air", 157, 0, 2, 0.35, 41.9, 40),
    "Thermalright Royal Pretor 130": ("air", 158, 0, 2, 0.26, 38, 40),
    "Thermalright Assassin X 120 R SE": ("air", 148, 0, 1, 0.42, 32, None),
    "Scythe Mugen 6": ("air", 154, 0, 1, 0.33, 33, 40),
    "ID-Cooling Frozn A720": ("air", 158, 0, 2, 0.28, 38, 40),
    "Arctic Freezer 36": ("air", 159, 0, 2, 0.33, 36, None),
    "Noctua NH-D15 G2 (HBC/LBC)": ("air", 168, 0, 2, 0.21, 34, 32),
    "Noctua NH-U12A": ("air", 158, 0, 2, 0.30, 33, None),
    "Noctua NH-P1": ("passive", 158, 0, 0, 0.55, 0, None),
    "DeepCool AK620": ("air", 160, 0, 2, 0.33, 36, 43),
    "DeepCool AK400": ("air", 155, 0, 1, 0.40, 32, None),
    "be quiet! Dark Rock Pro 5": ("air", 168, 0, 2, 0.27, 33, 40),
    "ID-Cooling SE-214-XT ARGB": ("air", 150, 0, 1, 0.47, 37.9, None),
    "Arctic Liquid Freezer III (Pro) 360": ("aio", 360, 63, 3, 0.23, 39.8, None),
    "Thermalright Frozen Prism 360": ("aio", 360, 52, 3, 0.25, 40, None),
    "Thermalright Grand Vision 360": ("aio", 360, 53, 3, 0.235, 42, None),
    "Thermalright Wonder Vision 360 UB": ("aio", 360, 52, 3, 0.235, 47, None),
    "ID-Cooling FX360 INF": ("aio", 360, 52, 3, 0.24, 40.9, None),
    "Silverstone IceMyst 360": ("aio", 360, 53, 3, 0.24, 38.2, None),
    "Lian Li Galahad II LCD 280": ("aio", 280, 57, 2, 0.24, 36, None),
    "Lian Li Galahad II Trinity Perf. 240": ("aio", 240, 52, 2, 0.25, 36, None),
    "Cooler Master MasterLiquid 240 Atmos": ("aio", 240, 52, 2, 0.27, 36, None),
    "NZXT Kraken (2024) 360": ("aio", 360, 52, 3, 0.24, 38, None),
    "Corsair iCUE Link Titan 360 RX": ("aio", 360, 52, 3, 0.24, 38, None),
}
COOLER_EST_PRICE = {"Silverstone IceMyst 360": 99.99}


def import_coolers(wb):
    out = []
    for r in rows(wb["Coolers"]):
        name = s(r["Cooler"])
        typ, size, thick, fans, rth, noise, ramc = COOLERS[name]
        brand = name.split(" ")[0] if not name.startswith(("be quiet!", "Cooler Master", "Lian Li")) else \
            " ".join(name.split(" ")[:2])
        rec = Rec(id=slug(name), brand=brand, model=name)
        rec["type"] = typ
        hcell = s(r["Height_mm_or_Rad"])
        if typ in ("air", "passive"):
            rec.put("height_mm", size, hcell if num(hcell) else "n/s")
        else:
            rec["radiator_mm"] = size
            rec.put("radiator_thickness_mm", thick, s(r["Rad_thickness_mm (rad+fan)"]))
            rec.est("pump_height_mm", 60)
        rec["fans"] = fans
        socks = s(r["Sockets (AM5 / LGA1851 / LGA1700)"])
        rec.put("sockets", ["AM5", "LGA1851", "LGA1700"], socks)
        rec.est("rth_c_per_w", rth)
        rec.put("noise_dba", noise, s(r["Noise"]) if num(s(r["Noise"])) else "n/s")
        if typ == "air":
            if ramc is None:
                rec["ram_clearance_mm"] = None
            else:
                rec.est("ram_clearance_mm", ramc) if not num(s(r["RAM_clearance_mm"])) else \
                    rec.put("ram_clearance_mm", num(r["RAM_clearance_mm"]), r["RAM_clearance_mm"])
        p = s(r["Price_USD"])
        if num(p) is None:
            rec.est("price", price(COOLER_EST_PRICE.get(name, 99.99), AS_OF, "ssembl estimate"))
        else:
            rec.put("price", price(num(p, "mid"), "2026-11-15", "datasheet Coolers tab"),
                    p if not p.startswith("U") else "U")
        rec["notes"] = s(r["Measured_performance"])
        status = s(r["Data_status"])
        if status.startswith("U"):
            rec._tags.append("unverified")
        out.append(rec.finish(status))
    return out


# ------------------------------------------------------------------ main ---

def apply_overrides(name: str, items: list[dict], ov: dict) -> int:
    """Apply reviewed corrections from data/verified/overrides.json (see its "about" field)."""
    table = ov.get(name, {})
    known = {i["id"] for i in items}
    missing = set(table) - known
    if missing:
        raise SystemExit(f"overrides for unknown {name}: {sorted(missing)}")
    for it in items:
        e = table.get(it["id"])
        if not e:
            continue
        for k, v in e.get("set", {}).items():
            if v is None:
                it.pop(k, None)
            else:
                it[k] = v
        est = [f for f in it.get("estimated_fields", []) if f not in e.get("verified", [])]
        est += [f for f in e.get("derived", []) if f not in est]
        it["estimated_fields"] = est
        # record quality: "unverified" never survives a review; what is left is estimate or better
        tag = it["dq"]["tag"]
        if tag == "unverified":
            tag = "estimate" if est else "spec"
        if not est and tag == "estimate":
            tag = "spec"
        refs = ", ".join(ov["sources"][s] for s in e.get("sources", []))
        note = "; ".join(x for x in (e.get("note", ""), f"checked {ov['checked']}" + (f": {refs}" if refs else "")) if x)
        it["dq"] = {"tag": tag, "note": note}
        if not it["estimated_fields"]:
            del it["estimated_fields"]
    return len(table)


def write(path: Path, obj):
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(json.dumps(obj, indent=2, ensure_ascii=False) + "\n", encoding="utf-8")


def main(argv):
    if len(argv) != 3:
        print(__doc__)
        return 2
    wb = openpyxl.load_workbook(argv[1], data_only=True)
    out = Path(argv[2])
    cpus, up_cpu = import_cpus(wb)
    gpus, up_gpu = import_gpus(wb)
    chipsets, up_chip = import_chipsets(wb)
    boards = import_boards(wb, chipsets)
    mem_us, mem_eu = import_memory(wb)
    cat = out / "catalog"
    meta = {"schema_version": 1, "prices_as_of": AS_OF, "currency": "USD",
            "source": "ssembl_pc_parts_datasheet_dec2026.xlsx"}
    ov_path = out / "verified" / "overrides.json"
    ov = json.loads(ov_path.read_text(encoding="utf-8")) if ov_path.exists() else {"sources": {}}
    for name, items in [("cpus", cpus), ("gpus", gpus), ("chipsets", chipsets), ("motherboards", boards),
                        ("memory", mem_us), ("storage", import_storage(wb)), ("psus", import_psus(wb)),
                        ("cases", import_cases(wb)), ("coolers", import_coolers(wb))]:
        ids = [i["id"] for i in items]
        dup = {i for i in ids if ids.count(i) > 1}
        if dup:
            raise SystemExit(f"duplicate ids in {name}: {dup}")
        n_ov = apply_overrides(name, items, ov)
        write(cat / f"{name}.json", {**meta, "items": items})
        print(f"{name:13s} {len(items):3d}  ({n_ov} reviewed)")
    write(cat / "memory_eu.json", {**meta, "currency": "EUR", "items": mem_eu})
    write(cat / "upcoming.json", {**meta, "items": up_cpu + up_gpu + up_chip})
    (cat / "VERSION").write_text(AS_OF + "\n")
    lines = ["# Data sources", "",
             "Catalog data is imported from the ssembl research datasheet "
             f"(prices as of {AS_OF}). Benchmarks and specifications are facts with attribution; "
             "no review text is copied. Bracketed tags refer to the source list of each research notes file.", ""]
    cur = None
    for r in rows(wb["Sources"]):
        f = s(r["Notes file"])
        if f != cur:
            lines += ["", f"## {f}", ""]
            cur = f
        lines.append(f"- {s(r['Source'])}")
    if ov.get("sources"):
        lines += ["", "## Reviewed corrections (data/verified/overrides.json)", "",
                  f"Checked {ov.get('checked', '')}. CPU gaming indices are Tom's Hardware 1080p gaming scores "
                  "rescaled to Ryzen 7 9800X3D = 100; Cinebench 2024 scores are Notebookcheck's.", ""]
        lines += [f"- {k}: {v}" for k, v in ov["sources"].items()]
    (out / "SOURCES.md").write_text("\n".join(lines) + "\n", encoding="utf-8")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))

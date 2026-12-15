#include "ssembl/database.hpp"

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#elif defined(__APPLE__)
#include <mach-o/dyld.h>
#endif

#include <algorithm>
#include "ssembl/catalog.hpp"

#include <cstdlib>
#include <fstream>
#include <nlohmann/json.hpp>
#include <set>

#ifndef SSEMBL_DEFAULT_DATA_DIR
#define SSEMBL_DEFAULT_DATA_DIR ""
#endif

namespace ssembl {

using nlohmann::json;
namespace fs = std::filesystem;

// ------------------------------------------------------------- strings ---

std::string_view toString(DQ dq) {
    switch (dq) {
    case DQ::Verified: return "verified";
    case DQ::Spec: return "spec";
    case DQ::Estimate: return "estimate";
    case DQ::Unverified: return "unverified";
    }
    return "unverified";
}

DQ dqFromString(std::string_view s) {
    if (s == "verified") return DQ::Verified;
    if (s == "spec") return DQ::Spec;
    if (s == "estimate") return DQ::Estimate;
    return DQ::Unverified;
}

std::string_view toString(Category c) {
    switch (c) {
    case Category::Cpu: return "CPU";
    case Category::Gpu: return "GPU";
    case Category::Motherboard: return "Motherboard";
    case Category::Memory: return "Memory";
    case Category::Storage: return "Storage";
    case Category::Psu: return "PSU";
    case Category::Case: return "Case";
    case Category::Cooler: return "Cooler";
    }
    return "?";
}

std::string_view pluralLabel(Category c) {
    switch (c) {
    case Category::Cpu: return "CPUs";
    case Category::Gpu: return "GPUs";
    case Category::Motherboard: return "Motherboards";
    case Category::Memory: return "Memory kits";
    case Category::Storage: return "Storage";
    case Category::Psu: return "Power supplies";
    case Category::Case: return "Cases";
    case Category::Cooler: return "CPU coolers";
    }
    return "?";
}

std::string_view toString(Resolution r) {
    switch (r) {
    case Resolution::R1080p: return "1080p";
    case Resolution::R1440p: return "1440p";
    case Resolution::R4K: return "4K";
    }
    return "?";
}

std::optional<Resolution> resolutionFromString(std::string_view s) {
    if (s == "1080p" || s == "1080") return Resolution::R1080p;
    if (s == "1440p" || s == "1440") return Resolution::R1440p;
    if (s == "4k" || s == "4K" || s == "2160p" || s == "2160") return Resolution::R4K;
    return std::nullopt;
}

std::string PartBase::displayName() const {
    if (model.rfind(brand, 0) == 0) return model;
    return brand + " " + model;
}

// ------------------------------------------------------------- loading ---

namespace {

json readJson(const fs::path& p) {
    std::ifstream f(p);
    if (!f) throw DataError("cannot open data file: " + p.string());
    try {
        return json::parse(f);
    } catch (const json::exception& e) {
        throw DataError("invalid JSON in " + p.string() + ": " + e.what());
    }
}

template <class T>
T req(const json& j, const char* key, const std::string& ctx) {
    if (!j.contains(key) || j[key].is_null()) throw DataError(ctx + ": missing field '" + key + "'");
    try {
        return j[key].get<T>();
    } catch (const json::exception& e) {
        throw DataError(ctx + ": bad field '" + key + "': " + e.what());
    }
}

template <class T>
T opt(const json& j, const char* key, T fallback) {
    if (!j.contains(key) || j[key].is_null()) return fallback;
    return j[key].get<T>();
}

void readBase(const json& j, PartBase& p, const std::string& file) {
    p.id = req<std::string>(j, "id", file);
    const std::string ctx = file + "/" + p.id;
    p.brand = req<std::string>(j, "brand", ctx);
    p.model = req<std::string>(j, "model", ctx);
    const json& pr = j.at("price");
    p.price.usd = req<double>(pr, "usd", ctx + "/price");
    p.price.asOf = opt<std::string>(pr, "as_of", "");
    p.price.source = opt<std::string>(pr, "source", "");
    p.msrpUsd = opt<double>(j, "msrp_usd", 0.0);
    if (j.contains("dq")) {
        p.dq = dqFromString(opt<std::string>(j["dq"], "tag", "unverified"));
        p.dqNote = opt<std::string>(j["dq"], "note", "");
    }
    p.estimatedFields = opt<std::vector<std::string>>(j, "estimated_fields", {});
}

FpsTable readFps(const json& j) {
    return FpsTable{{j.at("1080p").get<double>(), j.at("1440p").get<double>(), j.at("4k").get<double>()}};
}

template <class T, class Fn>
std::vector<T> readItems(const fs::path& dir, const char* name, Fn fn, std::string* asOf = nullptr) {
    const fs::path p = dir / "catalog" / (std::string(name) + ".json");
    json doc = readJson(p);
    if (opt<int>(doc, "schema_version", 0) != 1)
        throw DataError(p.string() + ": unsupported schema_version (expected 1)");
    if (asOf) *asOf = opt<std::string>(doc, "prices_as_of", "");
    std::vector<T> out;
    for (const auto& j : doc.at("items")) {
        T t;
        try {
            fn(j, t);
        } catch (const json::exception& e) {
            throw DataError(std::string(name) + ": " + e.what());
        }
        out.push_back(std::move(t));
    }
    return out;
}

std::map<std::string, double> numMap(const json& j) {
    std::map<std::string, double> m;
    if (!j.is_object()) return m;
    for (auto it = j.begin(); it != j.end(); ++it)
        if (it.value().is_number()) m[it.key()] = it.value().get<double>();
    return m;
}

}  // namespace

Database Database::load(const fs::path& dataDir) {
    Database db;
    db.dataDir = dataDir;
    if (!fs::exists(dataDir / "catalog")) throw DataError("no catalog/ folder in data dir " + dataDir.string());

    db.cpus = readItems<Cpu>(dataDir, "cpus", [](const json& j, Cpu& c) {
        readBase(j, c, "cpus");
        const std::string ctx = "cpus/" + c.id;
        c.arch = opt<std::string>(j, "arch", "");
        c.socket = req<std::string>(j, "socket", ctx);
        c.family = opt<std::string>(j, "family", "");
        c.cores = req<int>(j, "cores", ctx);
        c.threads = req<int>(j, "threads", ctx);
        c.pCores = opt<int>(j, "p_cores", c.cores);
        c.eCores = opt<int>(j, "e_cores", 0);
        c.baseGhz = opt<double>(j, "base_ghz", 0);
        c.boostGhz = opt<double>(j, "boost_ghz", 0);
        c.l3Mb = opt<double>(j, "l3_mb", 0);
        c.tdpW = req<double>(j, "tdp_w", ctx);
        c.maxPowerW = req<double>(j, "max_power_w", ctx);
        c.gamingPowerW = opt<double>(j, "gaming_power_w", c.tdpW * 0.6);
        c.loadPowerW = opt<double>(j, "load_power_w", c.maxPowerW);
        c.igpu = opt<bool>(j, "igpu", false);
        c.x3d = opt<bool>(j, "x3d", false);
        c.coolerIncluded = opt<bool>(j, "cooler_included", false);
        c.boxCooler = opt<std::string>(j, "box_cooler", "");
        c.cudimm = opt<bool>(j, "cudimm", false);
        c.memTypes = req<std::vector<std::string>>(j, "mem_types", ctx);
        c.memOfficialMts = opt<int>(j, "mem_official_mts", 5600);
        c.pcieGen = opt<int>(j, "pcie_gen", 5);
        c.gpuLanes = opt<int>(j, "gpu_lanes", 16);
        c.gamingIndex = req<double>(j, "gaming_index", ctx);
        c.stScore = opt<double>(j, "st_score", 0);
        c.mtScore = req<double>(j, "mt_score", ctx);
        c.thermalK = req<double>(j, "thermal_k", ctx);
        c.tjmaxC = req<double>(j, "tjmax_c", ctx);
        c.chipsets = req<std::vector<std::string>>(j, "chipsets", ctx);
        c.biosUpdateChipsets = opt<std::vector<std::string>>(j, "bios_update_chipsets", {});
        c.biosNote = opt<std::string>(j, "bios_note", "");
        c.release = opt<std::string>(j, "release", "");
        c.epsRequired = opt<int>(j, "eps_required", 1);
    }, &db.pricesAsOf);

    db.gpus = readItems<Gpu>(dataDir, "gpus", [](const json& j, Gpu& g) {
        readBase(j, g, "gpus");
        const std::string ctx = "gpus/" + g.id;
        g.arch = opt<std::string>(j, "arch", "");
        g.legacy = opt<bool>(j, "legacy", false);
        g.vramGb = req<double>(j, "vram_gb", ctx);
        g.vramType = opt<std::string>(j, "vram_type", "");
        g.busBits = opt<double>(j, "bus_bits", 0);
        g.tgpW = req<double>(j, "tgp_w", ctx);
        const json& pc = j.at("power_connectors");
        g.conn12v2x6 = opt<int>(pc, "12v2x6", 0);
        g.connPcie8 = opt<int>(pc, "pcie8", 0);
        g.psuRecW = req<double>(j, "psu_rec_w", ctx);
        g.pcieGen = req<int>(j, "pcie_gen", ctx);
        g.pcieLanes = req<int>(j, "pcie_lanes", ctx);
        g.lengthMm = req<double>(j, "length_mm", ctx);
        g.slots = req<double>(j, "slots", ctx);
        g.upscaler = opt<std::string>(j, "upscaler", "");
        g.frameGenMax = opt<int>(j, "frame_gen_max", 2);
        g.release = opt<std::string>(j, "release", "");
        g.fpsRaster = readFps(j.at("fps_raster"));
        g.fpsRt = readFps(j.at("fps_rt"));
    });

    {
        json doc = readJson(dataDir / "catalog" / "chipsets.json");
        for (const auto& j : doc.at("items")) {
            Chipset c;
            c.id = j.at("id").get<std::string>();
            c.socket = j.at("socket").get<std::string>();
            c.status = opt<std::string>(j, "status", "");
            c.cpuOc = opt<bool>(j, "cpu_oc", false);
            c.memOc = opt<bool>(j, "mem_oc", true);
            c.m2Gen5 = opt<bool>(j, "m2_gen5", false);
            c.gpuPcieGen = opt<int>(j, "gpu_pcie_gen", 4);
            c.maxDimmSlots = opt<int>(j, "max_dimm_slots", 4);
            db.chipsets.push_back(c);
        }
    }

    db.motherboards = readItems<Motherboard>(dataDir, "motherboards", [](const json& j, Motherboard& b) {
        readBase(j, b, "motherboards");
        const std::string ctx = "motherboards/" + b.id;
        b.socket = req<std::string>(j, "socket", ctx);
        b.chipset = req<std::string>(j, "chipset", ctx);
        b.formFactor = req<std::string>(j, "form_factor", ctx);
        b.memType = req<std::string>(j, "mem_type", ctx);
        b.wifi = opt<std::string>(j, "wifi", "");
        b.backConnect = opt<bool>(j, "back_connect", false);
        b.dimmSlots = req<int>(j, "dimm_slots", ctx);
        b.maxMemGb = req<int>(j, "max_mem_gb", ctx);
        b.maxMemMts = req<int>(j, "max_mem_mts", ctx);
        b.m2Slots = req<int>(j, "m2_slots", ctx);
        b.m2Gen5 = opt<int>(j, "m2_gen5", 0);
        b.pcieX16Gen = req<int>(j, "pcie_x16_gen", ctx);
        b.epsConnectors = opt<int>(j, "eps_connectors", 1);
    });

    db.memory = readItems<MemoryKit>(dataDir, "memory", [](const json& j, MemoryKit& m) {
        readBase(j, m, "memory");
        const std::string ctx = "memory/" + m.id;
        m.type = req<std::string>(j, "type", ctx);
        m.capacityGb = req<int>(j, "capacity_gb", ctx);
        m.modules = req<int>(j, "modules", ctx);
        m.moduleGb = opt<int>(j, "module_gb", m.modules ? m.capacityGb / m.modules : 0);
        m.speedMts = req<int>(j, "speed_mts", ctx);
        m.cas = req<int>(j, "cas", ctx);
        m.voltage = opt<double>(j, "voltage", 1.35);
        m.heightMm = req<double>(j, "height_mm", ctx);
        m.rgb = opt<bool>(j, "rgb", false);
        m.cudimm = opt<bool>(j, "cudimm", false);
        m.profiles = opt<std::vector<std::string>>(j, "profiles", {});
    });

    db.storage = readItems<Storage>(dataDir, "storage", [](const json& j, Storage& s) {
        readBase(j, s, "storage");
        const std::string ctx = "storage/" + s.id;
        s.interface = req<std::string>(j, "interface", ctx);
        s.formFactor = req<std::string>(j, "form_factor", ctx);
        s.capacityGb = req<int>(j, "capacity_gb", ctx);
        s.seqReadMbps = req<double>(j, "seq_read_mbps", ctx);
        s.seqWriteMbps = opt<double>(j, "seq_write_mbps", 0);
        s.tbw = opt<double>(j, "tbw", 0);
        s.dram = opt<bool>(j, "dram", false);
        s.heatsink = opt<std::string>(j, "heatsink", "");
    });

    db.psus = readItems<Psu>(dataDir, "psus", [](const json& j, Psu& p) {
        readBase(j, p, "psus");
        const std::string ctx = "psus/" + p.id;
        p.wattageW = req<int>(j, "wattage_w", ctx);
        p.efficiency = opt<std::string>(j, "efficiency", "");
        p.cybenetics = opt<std::string>(j, "cybenetics", "");
        p.atxVersion = req<double>(j, "atx_version", ctx);
        p.native12v2x6 = req<int>(j, "native_12v2x6", ctx);
        p.pcie8Count = req<int>(j, "pcie8_count", ctx);
        p.epsCount = req<int>(j, "eps_count", ctx);
        p.modular = opt<std::string>(j, "modular", "");
        p.formFactor = req<std::string>(j, "form_factor", ctx);
        p.lengthMm = req<double>(j, "length_mm", ctx);
        p.warrantyYears = opt<int>(j, "warranty_years", 0);
        p.tier = opt<std::string>(j, "tier", "");
    });

    db.cases = readItems<Case>(dataDir, "cases", [](const json& j, Case& c) {
        readBase(j, c, "cases");
        const std::string ctx = "cases/" + c.id;
        c.type = opt<std::string>(j, "type", "");
        c.notes = opt<std::string>(j, "notes", "");
        c.mbSupport = req<std::vector<std::string>>(j, "mb_support", ctx);
        c.backConnect = opt<bool>(j, "back_connect", false);
        c.maxGpuMm = req<double>(j, "max_gpu_mm", ctx);
        c.maxGpuFrontRadMm = opt<double>(j, "max_gpu_front_rad_mm", 0);
        c.maxCoolerMm = req<double>(j, "max_cooler_mm", ctx);
        c.radTopMm = req<int>(j, "rad_top_mm", ctx);
        c.radFrontMm = req<int>(j, "rad_front_mm", ctx);
        c.radSideMm = req<int>(j, "rad_side_mm", ctx);
        c.fansIncluded = opt<int>(j, "fans_included", 0);
        c.airflow = req<int>(j, "airflow", ctx);
        c.psuTypes = req<std::vector<std::string>>(j, "psu_types", ctx);
        c.psuMaxMm = req<double>(j, "psu_max_mm", ctx);
        c.expansionSlots = opt<int>(j, "expansion_slots", 7);
    });

    db.coolers = readItems<Cooler>(dataDir, "coolers", [](const json& j, Cooler& c) {
        readBase(j, c, "coolers");
        const std::string ctx = "coolers/" + c.id;
        c.type = req<std::string>(j, "type", ctx);
        c.heightMm = opt<double>(j, "height_mm", 0);
        c.radiatorMm = opt<int>(j, "radiator_mm", 0);
        c.radiatorThicknessMm = opt<double>(j, "radiator_thickness_mm", 0);
        c.pumpHeightMm = opt<double>(j, "pump_height_mm", 0);
        c.fans = opt<int>(j, "fans", 0);
        c.sockets = req<std::vector<std::string>>(j, "sockets", ctx);
        c.rth = req<double>(j, "rth_c_per_w", ctx);
        c.noiseDba = opt<double>(j, "noise_dba", 0);
        if (j.contains("ram_clearance_mm") && !j["ram_clearance_mm"].is_null())
            c.ramClearanceMm = j["ram_clearance_mm"].get<double>();
        c.notes = opt<std::string>(j, "notes", "");
    });

    // games
    {
        json doc = readJson(dataDir / "games.json");
        for (const auto& j : doc.at("items")) {
            Game g;
            const std::string ctx = "games/" + opt<std::string>(j, "id", "?");
            g.id = req<std::string>(j, "id", ctx);
            g.name = req<std::string>(j, "name", ctx);
            g.gpuFactor = req<double>(j, "gpu_factor", ctx);
            g.cpuFpsRef = req<double>(j, "cpu_fps_ref", ctx);
            auto v = req<std::vector<double>>(j, "vram_need_gb", ctx);
            if (v.size() != 3) throw DataError(ctx + ": vram_need_gb needs 3 values");
            g.vramNeedGb = {v[0], v[1], v[2]};
            g.rtVramExtraGb = opt<double>(j, "rt_vram_extra_gb", 0);
            if (j.contains("rt_factor") && !j["rt_factor"].is_null()) g.rtFactor = j["rt_factor"].get<double>();
            g.cacheSensitivity = opt<double>(j, "cache_sensitivity", 0.5);
            g.memSensitivity = opt<double>(j, "mem_sensitivity", 0.5);
            g.vramInSuite = opt<bool>(j, "vram_in_suite", false);
            if (j.contains("dq")) g.dq = dqFromString(opt<std::string>(j["dq"], "tag", "estimate"));
            db.games.push_back(g);
        }
    }

    // rules
    {
        json r = readJson(dataDir / "rules.json");
        Rules& R = db.rules;
        R.coolerHeightMarginMm = opt(r, "cooler_height_margin_mm", R.coolerHeightMarginMm);
        R.coolerHeightWarnMarginMm = opt(r, "cooler_height_warn_margin_mm", R.coolerHeightWarnMarginMm);
        R.frontRadiatorThicknessMm = opt(r, "front_radiator_thickness_mm", R.frontRadiatorThicknessMm);
        R.psuHeadroomFactor = opt(r, "psu_headroom_factor", R.psuHeadroomFactor);
        R.psuRoundToW = opt(r, "psu_round_to_w", R.psuRoundToW);
        R.psuLoadWarn = opt(r, "psu_load_warn", R.psuLoadWarn);
        R.psuLoadError = opt(r, "psu_load_error", R.psuLoadError);
        R.platformBaseW = opt(r, "platform_base_w", R.platformBaseW);
        R.perDriveW = opt(r, "per_drive_w", R.perDriveW);
        R.perFanW = opt(r, "per_fan_w", R.perFanW);
        R.aioPumpW = opt(r, "aio_pump_w", R.aioPumpW);
        R.twoDpcMaxMts = opt(r, "two_dpc_max_mts", R.twoDpcMaxMts);
        R.gpu8pinAdapterMinPcie8 = opt(r, "gpu_8pin_adapter_min_pcie8", R.gpu8pinAdapterMinPcie8);
        R.highPowerCpuW = opt(r, "high_power_cpu_w", R.highPowerCpuW);
        R.defaultRamClearanceMm = opt(r, "default_ram_clearance_mm", R.defaultRamClearanceMm);
        R.lowProfileRamMm = opt(r, "low_profile_ram_mm", R.lowProfileRamMm);
    }

    // calibration
    {
        json c = readJson(dataDir / "calibration.json");
        Calibration& K = db.calib;
        K.softminP = opt(c, "softmin_p", K.softminP);
        K.referenceCpu = opt(c, "reference_cpu", K.referenceCpu);
        K.referenceMemMts = opt(c, "reference_mem_mts", K.referenceMemMts);
        K.referenceMemCas = opt(c, "reference_mem_cas", K.referenceMemCas);
        K.quality = numMap(c.value("quality", json::object()));
        K.qualityCpu = numMap(c.value("quality_cpu", json::object()));
        K.upscaling = numMap(c.value("upscaling", json::object()));
        K.upscalingCpuCost = opt(c, "upscaling_cpu_cost", K.upscalingCpuCost);
        K.rtCpuFactor = opt(c, "rt_cpu_factor", K.rtCpuFactor);
        K.frameGenEfficiency = opt(c, "frame_gen_efficiency", K.frameGenEfficiency);
        K.frameGenLatencyMs = numMap(c.value("frame_gen_latency_ms", json::object()));
        const json vp = c.value("vram_penalty", json::object());
        K.vramShort = opt(vp, "short", K.vramShort);
        K.vramSevere = opt(vp, "severe", K.vramSevere);
        K.vramSevereRatio = opt(vp, "severe_ratio", K.vramSevereRatio);
        K.vramRt8gb4k = opt(vp, "rt_8gb_4k", K.vramRt8gb4k);
        const json pp = c.value("pcie_penalty", json::object());
        K.pcieX8Gen3 = opt(pp, "x8_gen3", K.pcieX8Gen3);
        K.pcieX8Gen4 = opt(pp, "x8_gen4", K.pcieX8Gen4);
        K.pcieX16Gen3 = opt(pp, "x16_gen3", K.pcieX16Gen3);
        K.memSpeedExp = opt(c, "mem_speed_exp", K.memSpeedExp);
        K.memLatencyExp = opt(c, "mem_latency_exp", K.memLatencyExp);
        K.x3dMemSensitivity = opt(c, "x3d_mem_sensitivity", K.x3dMemSensitivity);
        K.singleChannelFactor = opt(c, "single_channel_factor", K.singleChannelFactor);
        const json cb = c.value("cache_bonus", json::object());
        K.cacheBonusX3d = opt(cb, "x3d", K.cacheBonusX3d);
        K.cacheBonusNonX3d = opt(cb, "non_x3d", K.cacheBonusNonX3d);
        const json lr = c.value("low_ratio", json::object());
        K.lowBase = opt(lr, "base", K.lowBase);
        K.lowX3d = opt(lr, "x3d", K.lowX3d);
        K.lowSingleChannel = opt(lr, "single_channel", K.lowSingleChannel);
        K.lowVramShort = opt(lr, "vram_short", K.lowVramShort);
        K.lowRam16 = opt(lr, "ram_16gb", K.lowRam16);
        K.lowGpuBoundBonus = opt(lr, "gpu_bound_bonus", K.lowGpuBoundBonus);
        K.confidenceSpread = numMap(c.value("confidence_spread", json::object()));
        K.gpuGamingPowerFraction = opt(c, "gpu_gaming_power_fraction", K.gpuGamingPowerFraction);
        K.gpuIdleW = opt(c, "gpu_idle_w", K.gpuIdleW);
        K.efficiency50 = numMap(c.value("efficiency_50pct", json::object()));
        K.efficiencyLowLoadPenalty = opt(c, "efficiency_low_load_penalty", K.efficiencyLowLoadPenalty);
        K.caseRisePerW = numMap(c.value("case_rise_per_w", json::object()));
        K.gpuDeltaTC = opt(c, "gpu_delta_t_c", K.gpuDeltaTC);
        K.gpuHotC = opt(c, "gpu_hot_c", K.gpuHotC);
        K.ambientC = opt(c, "ambient_c", K.ambientC);
        K.perfPowerExp = opt(c, "perf_power_exp", K.perfPowerExp);
        const json boxes = c.value("box_coolers", json::object());
        for (const auto& [id, b] : boxes.items()) {
            BoxCooler bc;
            bc.id = id;
            bc.name = opt<std::string>(b, "name", id);
            bc.rth = opt(b, "rth", bc.rth);
            bc.heightMm = opt(b, "height_mm", bc.heightMm);
            bc.noiseDba = opt(b, "noise_dba", bc.noiseDba);
            bc.fans = opt(b, "fans", bc.fans);
            K.boxCoolers[id] = bc;
        }
        K.caseFanDba = opt(c, "case_fan_dba", K.caseFanDba);
        const json gn = c.value("gpu_noise", json::object());
        K.gpuNoiseBaseDba = opt(gn, "base_dba", K.gpuNoiseBaseDba);
        K.gpuNoisePer100W = opt(gn, "per_100w", K.gpuNoisePer100W);
        const json nl = c.value("noise_labels", json::object());
        K.noiseQuiet = opt(nl, "quiet", K.noiseQuiet);
        K.noiseAverage = opt(nl, "average", K.noiseAverage);
        K.storageLoadMultiplier = numMap(c.value("storage_load_multiplier", json::object()));
        K.gameLibraryGb = opt(c, "game_library_gb", K.gameLibraryGb);
        K.socketLongevity = numMap(c.value("socket_longevity", json::object()));
        const json sc = c.value("score", json::object());
        K.fpsFloor = opt(sc, "fps_floor", K.fpsFloor);
        K.fpsCeiling = opt(sc, "fps_ceiling", K.fpsCeiling);
        K.mtRef = opt(sc, "mt_ref", K.mtRef);
        K.fpsPerKusdRef = opt(sc, "fps_per_kusd_ref", K.fpsPerKusdRef);
        K.fpsPerWRef = opt(sc, "fps_per_w_ref", K.fpsPerWRef);
        for (const auto& t : c.value("tiers", json::array()))
            K.tiers.emplace_back(t.at(0).get<double>(), t.at(1).get<std::string>());
        const json en = c.value("energy", json::object());
        K.usdPerKwh = opt(en, "usd_per_kwh", K.usdPerKwh);
        K.hoursPerDay = opt(en, "hours_per_day", K.hoursPerDay);
    }

    // price history (optional, v1.1)
    if (const fs::path ph = dataDir / "prices" / "history.json"; fs::exists(ph)) {
        json doc = readJson(ph);
        PriceHistoryData& H = db.priceHistory;
        H.asOf = doc.value("as_of", db.pricesAsOf);
        const json markets = doc.value("markets", json::object());
        const json parts = doc.value("parts", json::object());
        for (const auto& [cat, m] : markets.items()) {
            const auto c = categoryFromString(cat);
            if (!c) throw DataError("prices/history.json: unknown market category '" + cat + "'");
            PriceMarket pm;
            pm.monthlyPct = m.value("monthly_pct", 0.0);
            pm.outlook = m.value("outlook", "stable");
            pm.note = m.value("note", "");
            pm.source = m.value("source", "");
            pm.indexLabel = m.value("index_label", "");
            const json index = m.value("index", json::array());
            for (const auto& pt : index)
                pm.index.emplace_back(pt.at("date").get<std::string>(), pt.at("value").get<double>());
            H.markets[*c] = std::move(pm);
        }
        for (const auto& [id, pts] : parts.items()) {
            auto& v = H.parts[id];
            for (const auto& pt : pts) {
                PricePoint p;
                p.date = pt.at("date").get<std::string>();
                p.usd = pt.at("usd").get<double>();
                p.kind = pt.value("kind", "street");
                p.source = pt.value("source", "");
                v.push_back(std::move(p));
            }
            std::sort(v.begin(), v.end(), [](const PricePoint& a, const PricePoint& b) { return a.date < b.date; });
        }
    }

    if (db.game("suite") == nullptr) throw DataError("games.json: missing the 'suite' entry");
    if (db.cpu(db.calib.referenceCpu) == nullptr)
        throw DataError("calibration.json: reference_cpu '" + db.calib.referenceCpu + "' not in catalog");
    auto problems = db.validate();
    if (!problems.empty()) {
        std::string msg = "catalog failed validation:";
        for (const auto& p : problems) msg += "\n  " + p;
        throw DataError(msg);
    }
    return db;
}

fs::path Database::executableDir(const char* argv0) {
    std::error_code ec;
#if defined(__linux__)
    if (auto self = fs::read_symlink("/proc/self/exe", ec); !ec) return self.parent_path();
#elif defined(_WIN32)
    {
        std::wstring buf(1024, L'\0');
        for (int i = 0; i < 6; ++i) {
            const DWORD n = GetModuleFileNameW(nullptr, buf.data(), static_cast<DWORD>(buf.size()));
            if (n == 0) break;
            if (n < buf.size()) return fs::path(buf.substr(0, n)).parent_path();
            buf.resize(buf.size() * 2);  // truncated: grow and retry
        }
    }
#elif defined(__APPLE__)
    {
        uint32_t size = 0;
        _NSGetExecutablePath(nullptr, &size);  // reports the needed size
        std::string buf(size + 1, '\0');
        if (_NSGetExecutablePath(buf.data(), &size) == 0) {
            const fs::path exe(buf.c_str());
            const auto c = fs::canonical(exe, ec);
            return ec ? exe.parent_path() : c.parent_path();
        }
    }
#endif
    if (!argv0 || !*argv0) return {};
    fs::path p(argv0);
    if (p.has_parent_path()) {
        auto c = fs::canonical(p, ec);
        return ec ? fs::absolute(p).parent_path() : c.parent_path();
    }
    // bare name: search PATH like the shell did
    if (const char* path = std::getenv("PATH")) {
#if defined(_WIN32)
        const char sep = ';';
#else
        const char sep = ':';
#endif
        std::string all(path);
        size_t start = 0;
        while (start <= all.size()) {
            const size_t end = all.find(sep, start);
            const fs::path dir = all.substr(start, end == std::string::npos ? std::string::npos : end - start);
            for (const char* ext : {"", ".exe"}) {
                const fs::path cand = dir / (p.string() + ext);
                if (!dir.empty() && fs::exists(cand, ec)) return fs::canonical(cand, ec).parent_path();
            }
            if (end == std::string::npos) break;
            start = end + 1;
        }
    }
    return fs::current_path(ec);
}

fs::path Database::findDataDir(const fs::path& explicitDir, const fs::path& exeDir) {
    auto ok = [](const fs::path& p) { return !p.empty() && fs::exists(p / "catalog" / "cpus.json"); };
    if (!explicitDir.empty()) {
        if (ok(explicitDir)) return explicitDir;
        throw DataError("data folder not found or incomplete: " + explicitDir.string());
    }
    std::vector<fs::path> candidates;
    if (const char* env = std::getenv("SSEMBL_DATA")) candidates.emplace_back(env);
    if (!exeDir.empty()) {
        candidates.push_back(exeDir / "data");
        candidates.push_back(exeDir / ".." / "share" / "ssembl" / "data");
        candidates.push_back(exeDir / ".." / "Resources" / "data");
    }
    candidates.push_back(fs::current_path() / "data");
    candidates.emplace_back(SSEMBL_DEFAULT_DATA_DIR);
    for (const auto& c : candidates)
        if (ok(c)) return fs::weakly_canonical(c);
    throw DataError("could not find the ssembl data folder; pass --data <dir> or set SSEMBL_DATA");
}

// ------------------------------------------------------------- lookups ---

namespace {
template <class T>
const T* findById(const std::vector<T>& v, const std::string& id) {
    for (const auto& x : v)
        if (x.id == id) return &x;
    return nullptr;
}
}  // namespace

const Cpu* Database::cpu(const std::string& id) const { return findById(cpus, id); }
const Gpu* Database::gpu(const std::string& id) const { return findById(gpus, id); }
const Motherboard* Database::motherboard(const std::string& id) const { return findById(motherboards, id); }
const MemoryKit* Database::memoryKit(const std::string& id) const { return findById(memory, id); }
const Storage* Database::drive(const std::string& id) const { return findById(storage, id); }
const Psu* Database::psu(const std::string& id) const { return findById(psus, id); }
const Case* Database::pcCase(const std::string& id) const { return findById(cases, id); }
const Cooler* Database::cooler(const std::string& id) const { return findById(coolers, id); }
const Chipset* Database::chipset(const std::string& id) const { return findById(chipsets, id); }
const Game* Database::game(const std::string& id) const { return findById(games, id); }

const PartBase* Database::part(Category c, const std::string& id) const {
    switch (c) {
    case Category::Cpu: return cpu(id);
    case Category::Gpu: return gpu(id);
    case Category::Motherboard: return motherboard(id);
    case Category::Memory: return memoryKit(id);
    case Category::Storage: return drive(id);
    case Category::Psu: return psu(id);
    case Category::Case: return pcCase(id);
    case Category::Cooler: return cooler(id);
    }
    return nullptr;
}

void Database::forEach(Category c, const std::function<void(const PartBase&)>& fn) const {
    auto each = [&](const auto& v) {
        for (const auto& x : v) fn(x);
    };
    switch (c) {
    case Category::Cpu: each(cpus); break;
    case Category::Gpu: each(gpus); break;
    case Category::Motherboard: each(motherboards); break;
    case Category::Memory: each(memory); break;
    case Category::Storage: each(storage); break;
    case Category::Psu: each(psus); break;
    case Category::Case: each(cases); break;
    case Category::Cooler: each(coolers); break;
    }
}

size_t Database::count(Category c) const {
    size_t n = 0;
    forEach(c, [&](const PartBase&) { ++n; });
    return n;
}

std::vector<std::string> Database::validate() const {
    std::vector<std::string> out;
    for (const auto& [id, pts] : priceHistory.parts) {
        bool found = false;
        for (Category c : kAllCategories) found = found || part(c, id) != nullptr;
        if (!found) out.push_back("prices/history.json: unknown part id " + id);
        for (const auto& p : pts) {
            if (p.usd <= 0) out.push_back("prices/history.json: " + id + " has a non-positive price");
            if (p.date.size() < 7 || p.date > priceHistory.asOf)
                out.push_back("prices/history.json: " + id + " has a bad or future date " + p.date);
        }
    }
    for (Category c : kAllCategories) {
        std::set<std::string> seen;
        forEach(c, [&](const PartBase& p) {
            if (!seen.insert(p.id).second) out.push_back(std::string(toString(c)) + ": duplicate id " + p.id);
            if (p.price.usd <= 0) out.push_back(p.id + ": price must be positive");
        });
    }
    for (const auto& b : motherboards) {
        const Chipset* ch = chipset(b.chipset);
        if (!ch) out.push_back(b.id + ": unknown chipset " + b.chipset);
        else if (ch->socket != b.socket) out.push_back(b.id + ": chipset/socket mismatch");
    }
    for (const auto& g : gpus)
        for (int r = 0; r < 3; ++r)
            if (g.fpsRaster.v[r] <= 0 || g.fpsRt.v[r] <= 0) out.push_back(g.id + ": missing suite fps");
    for (const auto& c : cpus)
        if (c.gamingIndex <= 0 || c.mtScore <= 0) out.push_back(c.id + ": missing performance index");
    return out;
}

}  // namespace ssembl

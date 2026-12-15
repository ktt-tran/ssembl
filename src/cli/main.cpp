// ssembl-cli: scriptable front end over ssembl_core (PRD FR-CLI-1).
#include <CLI/CLI.hpp>
#include <algorithm>
#include <cmath>
#include <filesystem>
#include <format>
#include <fstream>
#include <iostream>
#include <nlohmann/json.hpp>

#include "ssembl/report.hpp"

using namespace ssembl;
namespace fs = std::filesystem;

namespace {

struct Common {
    std::string dataDir;
    bool json = false;
    std::string res = "1440p", quality = "ultra", upscaling = "off", workload = "gaming";
    bool rt = false;
    int frameGen = 1;
    double ambient = 22;
    std::vector<std::string> games;
};

void addScenarioOptions(CLI::App* sub, Common& c) {
    sub->add_option("--res", c.res, "Resolution")->check(CLI::IsMember({"1080p", "1440p", "4k"}))->capture_default_str();
    sub->add_option("--quality", c.quality, "Quality preset")
        ->check(CLI::IsMember({"medium", "high", "ultra"}))
        ->capture_default_str();
    sub->add_flag("--rt", c.rt, "Enable ray tracing");
    sub->add_option("--upscaling", c.upscaling, "Upscaling mode")
        ->check(CLI::IsMember({"off", "quality", "balanced", "performance"}))
        ->capture_default_str();
    sub->add_option("--frame-gen", c.frameGen, "Frame generation factor (1 = off)")
        ->check(CLI::IsMember({1, 2, 3, 4, 6}))
        ->capture_default_str();
    sub->add_option("--ambient", c.ambient, "Ambient temperature in degC")->capture_default_str();
    sub->add_option("--games", c.games, "Game ids to simulate (default: all)");
    sub->add_option("--workload", c.workload, "gaming, rendering or mixed")
        ->check(CLI::IsMember({"gaming", "rendering", "mixed"}))
        ->capture_default_str();
}

Scenario scenarioFrom(const Common& c) {
    Scenario sc;
    sc.res = *resolutionFromString(c.res);
    sc.quality = *qualityFromString(c.quality);
    sc.upscaling = *upscalingFromString(c.upscaling);
    sc.workload = *workloadFromString(c.workload);
    sc.rayTracing = c.rt;
    sc.frameGen = c.frameGen;
    sc.ambientC = c.ambient;
    sc.games = c.games;
    return sc;
}

std::vector<Build> loadAll(const std::vector<std::string>& files) {
    std::vector<Build> out;
    for (const auto& f : files)
        for (auto& b : loadBuildFile(f)) out.push_back(std::move(b));
    return out;
}

void writeOut(const std::string& text, const std::string& path) {
    if (path.empty() || path == "-") {
        std::cout << text;
        return;
    }
    std::ofstream f(path);
    if (!f) throw std::runtime_error("cannot write " + path);
    f << text;
    std::cerr << "wrote " << path << "\n";
}

std::string pad(std::string s, size_t w) {
    if (s.size() > w) s = s.substr(0, w - 1) + "~";
    return s + std::string(w - s.size(), ' ');
}

void printIssues(const CheckResult& cr) {
    if (cr.issues.empty()) std::cout << "  No compatibility issues.\n";
    for (const auto& i : cr.issues) {
        std::cout << std::format("  {:<7} {:<7} {}\n", toString(i.severity), i.ruleId, i.message);
        std::cout << std::format("                  fix: {}\n", i.fix);
    }
}

void printSim(const Database& db, const BuildReport& r, const Scenario& sc, bool trace) {
    const SimResult& s = r.sim;
    std::cout << std::format("\n{}  ({})\n", r.build.name, scenarioLabel(sc));
    std::cout << std::string(78, '-') << "\n";
    for (const auto& l : s.cost.lines)
        std::cout << std::format("  {:<12}{}  ${:>8.2f}  {}\n", toString(l.category), pad(l.name, 44), l.usd, l.asOf);
    std::cout << std::format("  {:<12}{}  ${:>8.2f}   prices as of {}\n", "Total", pad("", 44), s.cost.totalUsd,
                             db.pricesAsOf);
    if (!s.complete) {
        std::cout << "  Incomplete: missing ";
        for (size_t i = 0; i < s.missing.size(); ++i) std::cout << (i ? ", " : "") << s.missing[i];
        std::cout << "\n";
    }
    std::cout << "\n  " << pad("Game", 32) << "   avg    range     1%low  limited   cpu    gpu\n";
    for (const auto& g : s.games) {
        std::cout << std::format("  {} {:>6.0f}  {:>4.0f}-{:<4.0f}  {:>6.0f}  {:<8} {:>5.0f}  {:>5.0f}", pad(g.name, 32), g.fps,
                                 g.fpsLo, g.fpsHi, g.low1, g.limiter, g.cpuFps, g.gpuFps);
        if (g.displayedFps > g.fps + 0.5) std::cout << std::format("  ({:.0f} with frame gen)", g.displayedFps);
        if (g.vramShort) std::cout << "  VRAM short";
        std::cout << "\n";
        if (trace)
            for (const auto& t : g.trace) std::cout << "      " << t << "\n";
    }
    std::cout << std::format("\n  Suite average 1080p / 1440p / 4K: {:.0f} / {:.0f} / {:.0f} fps\n", s.suiteFpsByRes[0],
                             s.suiteFpsByRes[1], s.suiteFpsByRes[2]);
    std::cout << std::format("  Power   {:.0f} W gaming, {:.0f} W peak, PSU minimum {:.0f} W", s.power.gamingW,
                             s.power.peakW, s.power.psuMinW);
    if (s.power.psuW > 0)
        std::cout << std::format(" (have {:.0f} W, {:.0f}% peak load, ~${:.0f}/yr)", s.power.psuW, s.power.peakLoad * 100,
                                 s.power.yearlyCostUsd);
    std::cout << std::format("\n  CPU     {:.0f} degC load / {:.0f} degC gaming ({}){}\n", s.thermal.cpuTempLoadC,
                             s.thermal.cpuTempGamingC, s.thermal.coolerName,
                             s.thermal.throttles ? std::format(", throttles to {:.0f}% MT", s.thermal.mtPerfFactor * 100) : "");
    std::cout << std::format("  Noise   {:.0f} dBA ({})   Storage {} GB, {}, load x{:.2f}\n", s.noise.dba, s.noise.label,
                             s.storage.totalGb, s.storage.bootClass, s.storage.loadMultiplier);
    if (trace) {
        for (const auto& t : s.power.trace) std::cout << "      " << t << "\n";
        for (const auto& t : s.thermal.trace) std::cout << "      " << t << "\n";
        for (const auto& t : s.noise.trace) std::cout << "      " << t << "\n";
    }
    const auto& sc2 = s.scores;
    std::cout << std::format("  Scores  gaming {:.0f}/{:.0f}/{:.0f} (1080p/1440p/4K)  workstation {:.0f}  value {:.0f}  "
                             "efficiency {:.0f}  thermals {:.0f}  upgrade {:.0f}\n",
                             sc2.gaming[0], sc2.gaming[1], sc2.gaming[2], sc2.workstation, sc2.value, sc2.efficiency,
                             sc2.thermals, sc2.upgradeability);
    std::cout << std::format("  Overall {:.0f}/100, {}. {}\n", sc2.overall, sc2.tier, sc2.targetResolution);
}

void printAdvice(const Advice& a) {
    std::cout << "\n  Advisor: " << a.verdict << "\n";
    for (const auto& b : a.balance) std::cout << "   - " << b.title << ". " << b.detail << "\n";
    if (!a.upgrades.empty()) std::cout << "  Upgrades (best value first):\n";
    for (const auto& u : a.upgrades) std::cout << "   + " << u.title << "\n       " << u.detail << "\n";
    if (!a.savings.empty()) std::cout << "  Savings:\n";
    for (const auto& u : a.savings) std::cout << "   $ " << u.title << " (" << u.detail << ")\n";
}

double partScore(const PartBase& p, Category c) {
    switch (c) {
    case Category::Cpu: return static_cast<const Cpu&>(p).gamingIndex;
    case Category::Gpu: return static_cast<const Gpu&>(p).fpsRaster.at(Resolution::R1440p);
    case Category::Psu: return static_cast<const Psu&>(p).wattageW;
    case Category::Memory: return static_cast<const MemoryKit&>(p).capacityGb;
    case Category::Storage: return static_cast<const Storage&>(p).capacityGb;
    case Category::Cooler: return 1.0 / static_cast<const Cooler&>(p).rth;
    case Category::Case: return static_cast<const Case&>(p).maxGpuMm;
    case Category::Motherboard: return static_cast<const Motherboard&>(p).m2Slots;
    }
    return 0;
}

std::string keySpecs(const PartBase& p, Category c) {
    switch (c) {
    case Category::Cpu: {
        auto& x = static_cast<const Cpu&>(p);
        return std::format("{} {}C/{}T {:.1f}GHz idx {:.0f} MT {:.0f} {}W", x.socket, x.cores, x.threads, x.boostGhz,
                           x.gamingIndex, x.mtScore, x.maxPowerW);
    }
    case Category::Gpu: {
        auto& x = static_cast<const Gpu&>(p);
        return std::format("{}GB {}W {}mm 1440p {:.0f}fps RT {:.0f}", x.vramGb, x.tgpW, x.lengthMm,
                           x.fpsRaster.at(Resolution::R1440p), x.fpsRt.at(Resolution::R1440p));
    }
    case Category::Motherboard: {
        auto& x = static_cast<const Motherboard&>(p);
        return std::format("{} {} {} {}xDIMM {}xM.2 PCIe{}", x.socket, x.chipset, x.formFactor, x.dimmSlots, x.m2Slots,
                           x.pcieX16Gen);
    }
    case Category::Memory: {
        auto& x = static_cast<const MemoryKit&>(p);
        return std::format("{}GB {}x{} {}-{} CL{}", x.capacityGb, x.modules, x.moduleGb, x.type, x.speedMts, x.cas);
    }
    case Category::Storage: {
        auto& x = static_cast<const Storage&>(p);
        return std::format("{} {} {}GB {:.0f}MB/s", x.interface, x.formFactor, x.capacityGb, x.seqReadMbps);
    }
    case Category::Psu: {
        auto& x = static_cast<const Psu&>(p);
        return std::format("{}W {} ATX{:.1f} {} 12V-2x6:{}", x.wattageW, x.efficiency, x.atxVersion, x.formFactor,
                           x.native12v2x6);
    }
    case Category::Case: {
        auto& x = static_cast<const Case&>(p);
        return std::format("GPU {:.0f}mm cooler {:.0f}mm airflow {}/5", x.maxGpuMm, x.maxCoolerMm, x.airflow);
    }
    case Category::Cooler: {
        auto& x = static_cast<const Cooler&>(p);
        return x.isAio() ? std::format("AIO {}mm Rth {:.2f}", x.radiatorMm, x.rth)
                         : std::format("{} {:.0f}mm Rth {:.2f}", x.type, x.heightMm, x.rth);
    }
    }
    return "";
}

std::optional<Category> categoryFrom(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
    if (s == "cpu" || s == "cpus") return Category::Cpu;
    if (s == "gpu" || s == "gpus") return Category::Gpu;
    if (s == "motherboard" || s == "motherboards" || s == "board") return Category::Motherboard;
    if (s == "memory" || s == "ram") return Category::Memory;
    if (s == "storage" || s == "ssd" || s == "drive") return Category::Storage;
    if (s == "psu" || s == "psus") return Category::Psu;
    if (s == "case" || s == "cases") return Category::Case;
    if (s == "cooler" || s == "coolers") return Category::Cooler;
    return std::nullopt;
}

}  // namespace

int main(int argc, char** argv) {
    CLI::App app{"ssembl-cli: check, simulate and compare PC builds from the command line"};
    app.set_version_flag("--version", std::string("ssembl ") + "0.1.0");
    Common c;
    app.add_option("--data", c.dataDir, "Data folder (default: auto-detect)");
    app.add_flag("--json", c.json, "Print machine-readable JSON");
    app.require_subcommand(1);

    std::vector<std::string> files;
    std::string out, format = "md", category, query, sort = "price";
    bool trace = false, all = false;
    double maxPrice = 0, budget = 2000;
    std::string use = "gaming";
    bool sff = false, quiet = false;
    std::string compatWith;

    auto* check = app.add_subcommand("check", "Check builds for compatibility issues")->fallthrough();
    check->add_option("files", files, ".ssembl build files")->required()->check(CLI::ExistingFile);

    auto* sim = app.add_subcommand("sim", "Simulate builds: fps, power, thermals, noise, cost, scores")->fallthrough();
    sim->add_option("files", files, ".ssembl build files")->required()->check(CLI::ExistingFile);
    sim->add_flag("--trace", trace, "Explain every number");
    addScenarioOptions(sim, c);

    auto* compare = app.add_subcommand("compare", "Compare 2-4 builds side by side")->fallthrough();
    compare->add_option("files", files, ".ssembl build files")->required()->check(CLI::ExistingFile);
    addScenarioOptions(compare, c);

    auto* suggest = app.add_subcommand("suggest", "Advisor: balance checks and ranked upgrades")->fallthrough();
    suggest->add_option("files", files, ".ssembl build files")->required()->check(CLI::ExistingFile);
    addScenarioOptions(suggest, c);

    auto* exportCmd = app.add_subcommand("export", "Export builds as Markdown, HTML, CSV or JSON")->fallthrough();
    exportCmd->add_option("files", files, ".ssembl build files")->required()->check(CLI::ExistingFile);
    exportCmd->add_option("-f,--format", format, "md, html, csv or json")
        ->check(CLI::IsMember({"md", "html", "csv", "json"}))
        ->capture_default_str();
    exportCmd->add_option("-o,--out", out, "Output file (default: stdout)");
    addScenarioOptions(exportCmd, c);

    auto* catalog = app.add_subcommand("catalog", "List or search catalog parts")->fallthrough();
    catalog->add_option("category", category, "cpu, gpu, motherboard, memory, storage, psu, case, cooler")->required();
    catalog->add_option("query", query, "Text to search in brand/model/id");
    catalog->add_option("--max-price", maxPrice, "Only parts at or below this price (USD)");
    catalog->add_option("--sort", sort, "price, perf or value")
        ->check(CLI::IsMember({"price", "perf", "value"}))
        ->capture_default_str();
    catalog->add_option("--compatible-with", compatWith, "Only parts with no new errors in this build file")
        ->check(CLI::ExistingFile);

    auto* presets = app.add_subcommand("presets", "List the starter preset builds")->fallthrough();
    presets->add_option("-o,--out", out, "Write all presets to this .ssembl file");

    auto* wizard = app.add_subcommand("wizard", "Find the best build for a budget and use")->fallthrough();
    wizard->add_option("--budget", budget, "Budget in USD")->capture_default_str();
    wizard->add_option("--use", use, "gaming, rendering or mixed")
        ->check(CLI::IsMember({"gaming", "rendering", "mixed"}))
        ->capture_default_str();
    wizard->add_option("--res", c.res, "Target resolution")->check(CLI::IsMember({"1080p", "1440p", "4k"}))->capture_default_str();
    wizard->add_flag("--sff", sff, "Small form factor (Mini-ITX)");
    wizard->add_flag("--quiet", quiet, "Prefer quiet coolers");
    wizard->add_option("-o,--out", out, "Save the build to this .ssembl file");

    auto* validate = app.add_subcommand("validate-data", "Validate the data folder")->fallthrough();
    auto* calibrate = app.add_subcommand("calibrate", "Report model error against the benchmark tables")->fallthrough();
    calibrate->add_flag("--all", all, "Print every GPU and resolution");
    auto* rules = app.add_subcommand("rules", "List the compatibility rules")->fallthrough();

    CLI11_PARSE(app, argc, argv);

    try {
        const fs::path exeDir = fs::absolute(fs::path(argv[0])).parent_path();
        const Database db = Database::load(Database::findDataDir(c.dataDir, exeDir));
        const Scenario sc = scenarioFrom(c);

        if (*validate) {
            std::cout << std::format("Data OK: {} ({} CPUs, {} GPUs, {} boards, {} memory kits, {} drives, {} PSUs, "
                                     "{} cases, {} coolers, {} games), prices as of {}\n",
                                     db.dataDir.string(), db.cpus.size(), db.gpus.size(), db.motherboards.size(),
                                     db.memory.size(), db.storage.size(), db.psus.size(), db.cases.size(),
                                     db.coolers.size(), db.games.size() - 1, db.pricesAsOf);
            int bad = 0;
            for (const auto& b : loadPresets(db)) {
                const auto cr = RuleEngine(db).check(b);
                if (!cr.valid()) {
                    ++bad;
                    std::cout << "Preset has errors: " << b.name << "\n";
                }
            }
            return bad ? 1 : 0;
        }
        if (*rules) {
            for (const auto& r : ruleCatalog()) std::cout << std::format("{}  {:<14} {}\n", r.id, r.severity, r.title);
            return 0;
        }
        if (*check) {
            int errors = 0;
            nlohmann::json j = nlohmann::json::array();
            for (const auto& b : loadAll(files)) {
                const CheckResult cr = RuleEngine(db).check(b);
                errors += cr.count(Severity::Error);
                if (c.json) {
                    nlohmann::json is = nlohmann::json::array();
                    for (const auto& i : cr.issues)
                        is.push_back({{"rule", i.ruleId}, {"severity", toString(i.severity)}, {"message", i.message},
                                      {"fix", i.fix}, {"parts", i.parts}, {"suggestions", i.suggestions}});
                    j.push_back({{"name", b.name}, {"valid", cr.valid()}, {"issues", is}});
                } else {
                    std::cout << std::format("{}: {} ({} errors, {} warnings, {} info)\n", b.name,
                                             cr.valid() ? "compatible" : "NOT compatible", cr.count(Severity::Error),
                                             cr.count(Severity::Warning), cr.count(Severity::Info));
                    printIssues(cr);
                }
            }
            if (c.json) std::cout << j.dump(2) << "\n";
            return errors ? 2 : 0;
        }
        if (*sim || *suggest || *compare) {
            const auto builds = loadAll(files);
            if (*compare && (builds.size() < 2 || builds.size() > 4))
                throw std::runtime_error("compare needs 2 to 4 builds (got " + std::to_string(builds.size()) + ")");
            std::vector<BuildReport> reps;
            for (const auto& b : builds) reps.push_back(makeReport(db, b, sc, !*sim));
            if (c.json) {
                std::cout << toJsonReport(db, reps, sc);
                return 0;
            }
            if (*compare) {
                const std::string md = toMarkdown(db, reps, sc);
                const size_t a = md.find("## Comparison");
                const size_t b = md.find("\n## ", a + 5);
                std::cout << md.substr(a, b == std::string::npos ? std::string::npos : b - a) << "\n";
                return 0;
            }
            for (const auto& r : reps) {
                printSim(db, r, sc, trace);
                if (*sim) {
                    std::cout << "\n  Compatibility:\n";
                    printIssues(r.check);
                }
                if (*suggest) printAdvice(r.advice);
            }
            return 0;
        }
        if (*exportCmd) {
            const auto builds = loadAll(files);
            std::vector<BuildReport> reps;
            if (format != "csv")
                for (const auto& b : builds) reps.push_back(makeReport(db, b, sc));
            if (format == "md") writeOut(toMarkdown(db, reps, sc), out);
            else if (format == "html") writeOut(toHtml(db, reps, sc), out);
            else if (format == "json") writeOut(toJsonReport(db, reps, sc), out);
            else writeOut(partsCsv(db, builds), out);
            return 0;
        }
        if (*catalog) {
            const auto cat = categoryFrom(category);
            if (!cat) throw std::runtime_error("unknown category: " + category);
            std::optional<Build> base;
            if (!compatWith.empty()) base = loadBuildFile(compatWith).at(0);
            RuleEngine re(db);
            std::string q = query;
            std::transform(q.begin(), q.end(), q.begin(), [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
            std::vector<const PartBase*> hits;
            db.forEach(*cat, [&](const PartBase& p) {
                std::string hay = p.id + " " + p.brand + " " + p.model;
                std::transform(hay.begin(), hay.end(), hay.begin(), [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
                if (!q.empty() && hay.find(q) == std::string::npos) return;
                if (maxPrice > 0 && p.price.usd > maxPrice) return;
                if (base && !re.conflictsIfAdded(*base, *cat, p.id).empty()) return;
                hits.push_back(&p);
            });
            std::sort(hits.begin(), hits.end(), [&](auto* a, auto* b) {
                if (sort == "perf") return partScore(*a, *cat) > partScore(*b, *cat);
                if (sort == "value") return partScore(*a, *cat) / a->price.usd > partScore(*b, *cat) / b->price.usd;
                return a->price.usd < b->price.usd;
            });
            if (c.json) {
                nlohmann::json j = nlohmann::json::array();
                for (auto* p : hits)
                    j.push_back({{"id", p->id}, {"name", p->displayName()}, {"usd", p->price.usd},
                                 {"price_date", p->price.asOf}, {"dq", toString(p->dq)}, {"specs", keySpecs(*p, *cat)}});
                std::cout << j.dump(2) << "\n";
                return 0;
            }
            std::cout << std::format("{} ({} found, prices as of {})\n", pluralLabel(*cat), hits.size(), db.pricesAsOf);
            for (auto* p : hits)
                std::cout << std::format("  {} {}  ${:>8.2f}  {:<10} {}\n", pad(p->id, 40), pad(p->displayName(), 40),
                                         p->price.usd, toString(p->dq), keySpecs(*p, *cat));
            return 0;
        }
        if (*presets) {
            const auto ps = loadPresets(db);
            for (const auto& b : ps) {
                const BuildReport r = makeReport(db, b, sc, false);
                std::cout << shortSummary(r, sc) << "\n";
            }
            if (!out.empty()) {
                saveBuildFile(out, ps);
                std::cerr << "wrote " << out << "\n";
            }
            return 0;
        }
        if (*wizard) {
            WizardInput in;
            in.budgetUsd = budget;
            in.use = *workloadFromString(use);
            in.res = *resolutionFromString(c.res);
            in.smallFormFactor = sff;
            in.quiet = quiet;
            const WizardResult w = runWizard(db, in);
            for (const auto& e : w.explanation) std::cout << e << "\n";
            if (!w.found) return 1;
            Scenario s2 = sc;
            s2.res = in.res;
            s2.workload = in.use;
            printSim(db, makeReport(db, w.build, s2, false), s2, false);
            if (!out.empty()) {
                saveBuildFile(out, {w.build});
                std::cerr << "wrote " << out << "\n";
            }
            return 0;
        }
        if (*calibrate) {
            // Golden check: every catalog GPU with the reference CPU and memory must reproduce
            // the suite tables (GPU-bound accuracy, NFR-7).
            Simulator s(db);
            double sumErr = 0, maxErr = 0;
            int n = 0;
            for (const auto& g : db.gpus)
                for (bool rt : {false, true})
                    for (Resolution r : kAllResolutions) {
                        Build b;
                        b.cpu = db.calib.referenceCpu;
                        b.gpu = g.id;
                        b.memory = {"v-color-manta-xsky-ddr5-6000-cl30-32gb"};
                        b.cooler = "noctua-nh-d15-g2";
                        b.motherboard = "msi-mag-b850-tomahawk-wifi-ii";
                        Scenario s3;
                        s3.res = r;
                        s3.rayTracing = rt;
                        s3.games = {"suite"};
                        const double model = s.run(b, s3).suite.fps;
                        const double ref = rt ? g.fpsRt.at(r) : g.fpsRaster.at(r);
                        const double err = std::abs(model / ref - 1.0) * 100.0;
                        sumErr += err;
                        maxErr = std::max(maxErr, err);
                        ++n;
                        if (all)
                            std::cout << std::format("  {:<28} {:<5} {:<6} ref {:>6.1f} model {:>6.1f}  err {:.2f}%\n",
                                                     g.model, toString(r), rt ? "RT" : "raster", ref, model, err);
                    }
            std::cout << std::format("GPU-bound golden set: {} cases, MAPE {:.2f}%, max error {:.2f}% "
                                     "(target: within 10%, goal 5%)\n",
                                     n, sumErr / n, maxErr);
            std::cout << "Soft-min exponent p = " << db.calib.softminP
                      << "; mixed CPU/GPU cases are covered by tests/golden.\n";
            return maxErr <= 10 ? 0 : 1;
        }
    } catch (const std::exception& e) {
        std::cerr << "error: " << e.what() << "\n";
        return 1;
    }
    return 0;
}

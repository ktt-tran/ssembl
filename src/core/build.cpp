#include "ssembl/build.hpp"

#include <algorithm>
#include <fstream>
#include <nlohmann/json.hpp>
#include <sstream>

namespace ssembl {

using nlohmann::json;
namespace fs = std::filesystem;

int ResolvedBuild::moduleCount() const {
    int n = 0;
    for (auto* m : memory) n += m->modules;
    return n;
}

int ResolvedBuild::memoryGb() const {
    int n = 0;
    for (auto* m : memory) n += m->capacityGb;
    return n;
}

int ResolvedBuild::m2Count() const {
    return static_cast<int>(std::count_if(storage.begin(), storage.end(), [](auto* s) { return s->isM2(); }));
}

std::string ResolvedBuild::radiatorPosition(const std::string& requested) const {
    if (!cooler || !cooler->isAio() || !pcCase) return "";
    const int size = cooler->radiatorMm;
    auto fits = [&](const std::string& pos) {
        if (pos == "top") return pcCase->radTopMm >= size;
        if (pos == "front") return pcCase->radFrontMm >= size;
        if (pos == "side") return pcCase->radSideMm >= size;
        return false;
    };
    if (requested != "auto" && !requested.empty()) return requested;
    for (const char* pos : {"top", "side", "front"})
        if (fits(pos)) return pos;
    return "";
}

ResolvedBuild resolve(const Build& b, const Database& db) {
    ResolvedBuild r;
    auto look = [&](const std::string& id, auto getter) {
        if (id.empty()) return decltype(getter(id))(nullptr);
        auto* p = getter(id);
        if (!p) r.unknownIds.push_back(id);
        return p;
    };
    r.cpu = look(b.cpu, [&](const std::string& i) { return db.cpu(i); });
    r.gpu = look(b.gpu, [&](const std::string& i) { return db.gpu(i); });
    r.board = look(b.motherboard, [&](const std::string& i) { return db.motherboard(i); });
    r.cooler = look(b.cooler, [&](const std::string& i) { return db.cooler(i); });
    r.psu = look(b.psu, [&](const std::string& i) { return db.psu(i); });
    r.pcCase = look(b.pcCase, [&](const std::string& i) { return db.pcCase(i); });
    for (const auto& id : b.memory)
        if (auto* m = look(id, [&](const std::string& i) { return db.memoryKit(i); })) r.memory.push_back(m);
    for (const auto& id : b.storage)
        if (auto* s = look(id, [&](const std::string& i) { return db.drive(i); })) r.storage.push_back(s);
    r.extraFans = b.extraFans;
    r.radiatorRequest = b.radiatorPosition;
    if (!r.cooler && r.cpu && r.cpu->coolerIncluded) {
        auto it = db.calib.boxCoolers.find(r.cpu->boxCooler);
        if (it != db.calib.boxCoolers.end()) r.boxCooler = &it->second;
    }
    return r;
}

std::vector<std::pair<Category, const PartBase*>> partsOf(const ResolvedBuild& rb) {
    std::vector<std::pair<Category, const PartBase*>> v;
    if (rb.cpu) v.emplace_back(Category::Cpu, rb.cpu);
    if (rb.cooler) v.emplace_back(Category::Cooler, rb.cooler);
    if (rb.board) v.emplace_back(Category::Motherboard, rb.board);
    for (auto* m : rb.memory) v.emplace_back(Category::Memory, m);
    if (rb.gpu) v.emplace_back(Category::Gpu, rb.gpu);
    for (auto* s : rb.storage) v.emplace_back(Category::Storage, s);
    if (rb.psu) v.emplace_back(Category::Psu, rb.psu);
    if (rb.pcCase) v.emplace_back(Category::Case, rb.pcCase);
    return v;
}

namespace {
json toJson(const Build& b) {
    json j{{"name", b.name}};
    auto put = [&](const char* k, const std::string& v) {
        if (!v.empty()) j[k] = v;
    };
    put("cpu", b.cpu);
    put("cooler", b.cooler);
    put("motherboard", b.motherboard);
    j["memory"] = b.memory;
    put("gpu", b.gpu);
    j["storage"] = b.storage;
    put("psu", b.psu);
    put("case", b.pcCase);
    if (b.extraFans) j["extra_fans"] = b.extraFans;
    if (b.radiatorPosition != "auto") j["radiator_position"] = b.radiatorPosition;
    if (b.budgetUsd > 0) j["budget_usd"] = b.budgetUsd;
    put("notes", b.notes);
    return j;
}

Build fromJson(const json& j) {
    Build b;
    b.name = j.value("name", "Unnamed build");
    b.cpu = j.value("cpu", "");
    b.gpu = j.value("gpu", "");
    b.motherboard = j.value("motherboard", "");
    b.cooler = j.value("cooler", "");
    b.psu = j.value("psu", "");
    b.pcCase = j.value("case", "");
    b.memory = j.value("memory", std::vector<std::string>{});
    b.storage = j.value("storage", std::vector<std::string>{});
    b.extraFans = j.value("extra_fans", 0);
    b.radiatorPosition = j.value("radiator_position", "auto");
    b.budgetUsd = j.value("budget_usd", 0.0);
    b.notes = j.value("notes", "");
    return b;
}
}  // namespace

std::string buildsToJson(const std::vector<Build>& builds, int indent) {
    json doc{{"schema_version", kBuildSchemaVersion}, {"builds", json::array()}};
    for (const auto& b : builds) doc["builds"].push_back(toJson(b));
    return doc.dump(indent) + "\n";
}

std::vector<Build> buildsFromJson(const std::string& text) {
    json doc;
    try {
        doc = json::parse(text);
    } catch (const json::exception& e) {
        throw DataError(std::string("not a valid .ssembl file: ") + e.what());
    }
    std::vector<Build> out;
    try {
        if (doc.is_object() && doc.contains("builds")) {
            const int v = doc.value("schema_version", 0);
            if (v != kBuildSchemaVersion)
                throw DataError("unsupported .ssembl schema_version " + std::to_string(v));
            for (const auto& b : doc["builds"]) out.push_back(fromJson(b));
        } else if (doc.is_object()) {
            out.push_back(fromJson(doc));  // a bare build object is accepted too
        } else {
            throw DataError("a .ssembl file must be a JSON object");
        }
    } catch (const json::exception& e) {
        throw DataError(std::string("bad .ssembl content: ") + e.what());
    }
    return out;
}

std::vector<Build> loadBuildFile(const fs::path& p) {
    std::ifstream f(p);
    if (!f) throw DataError("cannot open " + p.string());
    std::stringstream ss;
    ss << f.rdbuf();
    return buildsFromJson(ss.str());
}

void saveBuildFile(const fs::path& p, const std::vector<Build>& builds) {
    std::ofstream f(p);
    if (!f) throw DataError("cannot write " + p.string());
    f << buildsToJson(builds);
}

std::vector<Build> loadPresets(const Database& db) {
    std::vector<Build> out;
    const fs::path dir = db.dataDir / "presets";
    if (!fs::exists(dir)) return out;
    std::vector<fs::path> files;
    for (const auto& e : fs::directory_iterator(dir))
        if (e.path().extension() == ".ssembl") files.push_back(e.path());
    std::sort(files.begin(), files.end());
    for (const auto& f : files)
        for (auto& b : loadBuildFile(f)) out.push_back(std::move(b));
    return out;
}

}  // namespace ssembl

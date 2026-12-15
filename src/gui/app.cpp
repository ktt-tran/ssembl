#include "app.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <format>
#include <fstream>
#include <functional>
#include <optional>

#include <imgui.h>
#include <imgui_internal.h>  // DockBuilder API for the default layout
#include <implot.h>

namespace ssembl::gui {
namespace {

constexpr ImVec4 kRed{0.94f, 0.36f, 0.36f, 1.0f};
constexpr ImVec4 kAmber{0.96f, 0.72f, 0.26f, 1.0f};
constexpr ImVec4 kGreen{0.42f, 0.82f, 0.48f, 1.0f};
constexpr ImVec4 kMuted{0.62f, 0.64f, 0.70f, 1.0f};
constexpr ImVec4 kAccent{0.40f, 0.66f, 0.98f, 1.0f};

constexpr const char* kWinScenario = "Scenario";
constexpr const char* kWinBuilds = "Build";
constexpr const char* kWinCatalog = "Catalog";
constexpr const char* kWinResults = "Results";
constexpr const char* kWinAdvisor = "Advisor";
constexpr const char* kWinCompare = "Compare";
constexpr const char* kWinPrices = "Price trends";

void text(const std::string& s) { ImGui::TextUnformatted(s.c_str()); }
void textColored(const ImVec4& c, const std::string& s) {
    ImGui::PushStyleColor(ImGuiCol_Text, c);
    ImGui::TextUnformatted(s.c_str());
    ImGui::PopStyleColor();
}
void wrapped(const std::string& s) { ImGui::TextWrapped("%s", s.c_str()); }

ImVec4 severityColor(Severity s) {
    switch (s) {
    case Severity::Error: return kRed;
    case Severity::Warning: return kAmber;
    case Severity::Info: return kAccent;
    }
    return kMuted;
}

ImVec4 dqColor(DQ d) {
    switch (d) {
    case DQ::Verified: return kGreen;
    case DQ::Spec: return kAccent;
    case DQ::Estimate: return kAmber;
    case DQ::Unverified: return kRed;
    }
    return kMuted;
}

ImVec4 scoreColor(double s) { return s >= 70 ? kGreen : s >= 45 ? kAmber : kRed; }

/// Trace lines behind a number, shown as a collapsible "why?" list (FR-PERF-8).
void traceNode(const char* label, const std::vector<std::string>& trace) {
    if (trace.empty()) return;
    if (ImGui::TreeNode(label)) {
        for (const auto& t : trace) {
            ImGui::Bullet();
            ImGui::SameLine();
            ImGui::PushStyleColor(ImGuiCol_Text, kMuted);
            wrapped(t);
            ImGui::PopStyleColor();
        }
        ImGui::TreePop();
    }
}

void scoreBar(const char* label, double value) {
    ImGui::TextUnformatted(label);
    ImGui::SameLine(150);
    ImGui::PushStyleColor(ImGuiCol_PlotHistogram, scoreColor(value));
    ImGui::ProgressBar(static_cast<float>(value / 100.0), ImVec2(-FLT_MIN, 0), std::format("{:.0f}", value).c_str());
    ImGui::PopStyleColor();
}

std::string money(double v) { return std::format("${:.0f}", v); }

std::string partName(const Database& db, Category c, const std::string& id) {
    if (id.empty()) return "";
    const PartBase* p = db.part(c, id);
    return p ? p->displayName() : id + " (unknown)";
}

const char* kQualityItems = "Medium\0High\0Ultra\0";
const char* kResItems = "1080p\0" "1440p\0" "4K\0";
const char* kUpscaleItems = "Off\0Quality\0Balanced\0Performance\0";
const char* kWorkloadItems = "Gaming\0Rendering\0Mixed\0";

}  // namespace

App::App(Database db) : db_(std::move(db)), sim_(db_), rules_(db_), advisor_(db_) {
    sc_.ambientC = db_.calib.ambientC;
    sc_.usdPerKwh = db_.calib.usdPerKwh;
    sc_.hoursPerDay = db_.calib.hoursPerDay;
    sc_.libraryGb = db_.calib.gameLibraryGb;
    gamePicked_.assign(db_.games.size(), 0);
    presets_ = loadPresets(db_);
}

void App::status(std::string msg) {
    statusMsg_ = std::move(msg);
    statusUntil_ = ImGui::GetTime() + 6.0;
}

void App::touch(BuildSlot& s) {
    s.check = rules_.check(s.build, true);
    s.sim = sim_.run(s.build, sc_);
    s.adviceReady = false;
    ++s.revision;
}

void App::resimulateAll() {
    for (auto& s : slots_) touch(s);
}

void App::ensureAdvice(BuildSlot& s) {
    if (s.adviceReady) return;
    s.advice = advisor_.advise(s.build, sc_, 3);
    s.adviceReady = true;
}

void App::addBuild(Build b) {
    BuildSlot s;
    s.build = std::move(b);
    slots_.push_back(std::move(s));
    touch(slots_.back());
    active_ = slots_.size() - 1;
    if (std::count_if(slots_.begin(), slots_.end(), [](const BuildSlot& x) { return x.inCompare; }) < 4)
        slots_.back().inCompare = true;
}

void App::loadPresetsIntoWorkspace(size_t maxCount) {
    for (size_t i = 0; i < presets_.size() && i < maxCount; ++i) addBuild(presets_[i]);
    if (slots_.empty()) addBuild(Build{});
    active_ = 0;
}

void App::selectBuild(size_t i) {
    if (i < slots_.size()) active_ = i;
}

void App::setCompare(const std::vector<size_t>& ids) {
    for (auto& s : slots_) s.inCompare = false;
    for (auto i : ids)
        if (i < slots_.size()) slots_[i].inCompare = true;
}

void App::setPart(Category c, const std::string& id, bool add) {
    Build& b = active().build;
    if (add && c == Category::Memory) b.memory.push_back(id);
    else if (add && c == Category::Storage) b.storage.push_back(id);
    else b = RuleEngine::withPart(b, c, id);
    touch(active());
}

// ---------------------------------------------------------------------------------------------
bool App::frame() {
    if (slots_.empty()) addBuild(Build{});
    active_ = std::min(active_, slots_.size() - 1);

    const ImGuiID dock = ImGui::DockSpaceOverViewport();
    if (!layoutDone_) {
        setupDockLayout(dock);
        layoutDone_ = true;
    }
    menuBar();
    scenarioPanel();
    buildsPanel();
    catalogPanel();
    resultsPanel();
    advisorPanel();
    comparePanel();
    wizardPopup();
    optimizerPopup();
    pricesWindow();
    filePopup();
    aboutPopup();
    return !quit_;
}

void App::setupDockLayout(unsigned dockId) {
    // Only build the default layout when imgui.ini has none (first start or View > Reset layout).
    ImGuiDockNode* node = ImGui::DockBuilderGetNode(dockId);
    if (!forceLayout_ && node && node->IsSplitNode()) return;
    forceLayout_ = false;
    ImGui::DockBuilderRemoveNode(dockId);
    ImGui::DockBuilderAddNode(dockId, ImGuiDockNodeFlags_DockSpace);
    ImGui::DockBuilderSetNodeSize(dockId, ImGui::GetMainViewport()->WorkSize);
    ImGuiID left = 0, center = 0, right = 0, top = 0, rest = 0, centerBottom = 0;
    ImGui::DockBuilderSplitNode(dockId, ImGuiDir_Up, 0.10f, &top, &rest);
    ImGui::DockBuilderSplitNode(rest, ImGuiDir_Left, 0.32f, &left, &center);
    ImGui::DockBuilderSplitNode(center, ImGuiDir_Right, 0.36f, &right, &center);
    ImGui::DockBuilderSplitNode(center, ImGuiDir_Down, 0.42f, &centerBottom, &center);
    ImGui::DockBuilderDockWindow(kWinScenario, top);
    ImGui::DockBuilderDockWindow(kWinBuilds, left);
    ImGui::DockBuilderDockWindow(kWinResults, center);
    ImGui::DockBuilderDockWindow(kWinCompare, center);
    ImGui::DockBuilderDockWindow(kWinCatalog, centerBottom);
    ImGui::DockBuilderDockWindow(kWinAdvisor, right);
    ImGui::DockBuilderFinish(dockId);
    ImGui::SetWindowFocus(kWinResults);
}

// ---------------------------------------------------------------------------------------------
void App::menuBar() {
    if (!ImGui::BeginMainMenuBar()) return;
    if (ImGui::BeginMenu("File")) {
        if (ImGui::MenuItem("New build")) addBuild(Build{});
        if (ImGui::MenuItem("Duplicate build")) {
            Build b = active().build;
            b.name += " (copy)";
            addBuild(std::move(b));
        }
        ImGui::BeginDisabled(slots_.size() < 2);
        if (ImGui::MenuItem("Remove build")) {
            slots_.erase(slots_.begin() + static_cast<long>(active_));
            active_ = std::min(active_, slots_.size() - 1);
            conflicts_.clear();
        }
        ImGui::EndDisabled();
        ImGui::Separator();
        auto openFile = [&](FileAction a, const char* defaultName) {
            fileAction_ = a;
            openFile_ = true;
            std::snprintf(filePath_, sizeof filePath_, "%s", defaultName);
        };
        if (ImGui::MenuItem("Open builds...")) openFile(FileAction::Open, "builds.ssembl");
        if (ImGui::MenuItem("Save builds...")) openFile(FileAction::Save, "builds.ssembl");
        ImGui::Separator();
        if (ImGui::MenuItem("Export Markdown...")) openFile(FileAction::ExportMd, "ssembl-report.md");
        if (ImGui::MenuItem("Export HTML...")) openFile(FileAction::ExportHtml, "ssembl-report.html");
        if (ImGui::MenuItem("Export parts CSV...")) openFile(FileAction::ExportCsv, "ssembl-parts.csv");
        if (ImGui::MenuItem("Copy summary to clipboard")) {
            const BuildReport r{active().build, active().check, active().sim, {}};
            ImGui::SetClipboardText(shortSummary(r, sc_).c_str());
            status("Summary copied to the clipboard.");
        }
        ImGui::Separator();
        if (ImGui::MenuItem("Quit")) quit_ = true;
        ImGui::EndMenu();
    }
    if (ImGui::BeginMenu("Presets")) {
        for (const auto& p : presets_)
            if (ImGui::MenuItem(p.name.c_str())) addBuild(p);
        ImGui::EndMenu();
    }
    if (ImGui::BeginMenu("Tools")) {
        if (ImGui::MenuItem("Build wizard...")) openWizard_ = true;
        if (ImGui::MenuItem("Budget optimizer...")) openOptimizer(false);
        ImGui::MenuItem("Price trends", nullptr, &showPrices_);
        ImGui::EndMenu();
    }
    if (ImGui::BeginMenu("View")) {
        if (ImGui::MenuItem("About ssembl")) openAbout_ = true;
        if (ImGui::MenuItem("Reset layout")) {
            forceLayout_ = true;
            layoutDone_ = false;
        }
        ImGui::EndMenu();
    }
    ImGui::SameLine(ImGui::GetWindowWidth() - 420);
    if (!statusMsg_.empty() && ImGui::GetTime() < statusUntil_) textColored(kGreen, statusMsg_);
    else textColored(kMuted, std::format("Prices as of {}  |  {} parts", db_.pricesAsOf,
                                         [&] {
                                             size_t n = 0;
                                             for (auto c : kAllCategories) n += db_.count(c);
                                             return n;
                                         }()));
    ImGui::EndMainMenuBar();
}

// ---------------------------------------------------------------------------------------------
void App::scenarioPanel() {
    if (!ImGui::Begin(kWinScenario)) {
        ImGui::End();
        return;
    }
    bool changed = false;
    const float w = 120;
    int res = static_cast<int>(sc_.res);
    ImGui::SetNextItemWidth(w);
    if (ImGui::Combo("Resolution", &res, kResItems)) sc_.res = static_cast<Resolution>(res), changed = true;
    ImGui::SameLine();
    int q = static_cast<int>(sc_.quality);
    ImGui::SetNextItemWidth(w);
    if (ImGui::Combo("Quality", &q, kQualityItems)) sc_.quality = static_cast<Quality>(q), changed = true;
    ImGui::SameLine();
    changed |= ImGui::Checkbox("Ray tracing", &sc_.rayTracing);
    ImGui::SameLine();
    int up = static_cast<int>(sc_.upscaling);
    ImGui::SetNextItemWidth(w);
    if (ImGui::Combo("Upscaling", &up, kUpscaleItems)) sc_.upscaling = static_cast<Upscaling>(up), changed = true;
    ImGui::SameLine();
    static const int fgValues[] = {1, 2, 3, 4, 6};
    int fgIndex = static_cast<int>(std::find(std::begin(fgValues), std::end(fgValues), sc_.frameGen) - std::begin(fgValues));
    ImGui::SetNextItemWidth(w);
    if (ImGui::Combo("Frame gen", &fgIndex, "Off\0" "2x\0" "3x\0" "4x\0" "6x\0")) {
        sc_.frameGen = fgValues[std::clamp(fgIndex, 0, 4)];
        changed = true;
    }
    ImGui::SameLine();
    int wl = static_cast<int>(sc_.workload);
    ImGui::SetNextItemWidth(w);
    if (ImGui::Combo("Workload", &wl, kWorkloadItems)) sc_.workload = static_cast<Workload>(wl), changed = true;

    float amb = static_cast<float>(sc_.ambientC);
    ImGui::SetNextItemWidth(w);
    if (ImGui::SliderFloat("Room C", &amb, 15, 35, "%.0f")) sc_.ambientC = amb, changed = true;
    ImGui::SameLine();
    float kwh = static_cast<float>(sc_.usdPerKwh);
    ImGui::SetNextItemWidth(w);
    if (ImGui::InputFloat("$/kWh", &kwh, 0.01f, 0.05f, "%.2f")) sc_.usdPerKwh = std::max(0.0f, kwh), changed = true;
    ImGui::SameLine();
    float hrs = static_cast<float>(sc_.hoursPerDay);
    ImGui::SetNextItemWidth(w);
    if (ImGui::SliderFloat("Hours/day", &hrs, 0, 16, "%.0f")) sc_.hoursPerDay = hrs, changed = true;
    ImGui::SameLine();
    float lib = static_cast<float>(sc_.libraryGb);
    ImGui::SetNextItemWidth(w);
    if (ImGui::InputFloat("Library GB", &lib, 100, 500, "%.0f")) sc_.libraryGb = std::max(0.0f, lib), changed = true;
    ImGui::SameLine();
    const std::string gamesLabel =
        sc_.games.empty() ? std::string("All games") : std::format("{} games", sc_.games.size());
    ImGui::SetNextItemWidth(w);
    if (ImGui::BeginCombo("Games", gamesLabel.c_str())) {
        for (size_t i = 0; i < db_.games.size(); ++i) {
            if (db_.games[i].id == "suite") continue;
            bool on = gamePicked_[i] != 0;
            if (ImGui::Checkbox(db_.games[i].name.c_str(), &on)) {
                gamePicked_[i] = on;
                sc_.games.clear();
                for (size_t j = 0; j < db_.games.size(); ++j)
                    if (gamePicked_[j]) sc_.games.push_back(db_.games[j].id);
                changed = true;
            }
        }
        ImGui::EndCombo();
    }
    ImGui::SameLine();
    int months = sc_.priceMonthsAhead;
    ImGui::SetNextItemWidth(w);
    if (ImGui::SliderInt("Prices in", &months, 0, 12, months == 0 ? "today" : "%d months")) {
        sc_.priceMonthsAhead = months;
        changed = true;
    }
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("Price every part as the market trend projects it N months from now (Tools > Price trends).");
    if (changed) resimulateAll();
    ImGui::End();
}

// ---------------------------------------------------------------------------------------------
void App::buildsPanel() {
    if (!ImGui::Begin(kWinBuilds)) {
        ImGui::End();
        return;
    }
    // build switcher
    if (ImGui::BeginTabBar("builds", ImGuiTabBarFlags_FittingPolicyScroll | ImGuiTabBarFlags_AutoSelectNewTabs)) {
        for (size_t i = 0; i < slots_.size(); ++i) {
            const std::string label = std::format("{}###b{}", slots_[i].build.name, i);
            ImGuiTabItemFlags flags = 0;
            if (ImGui::BeginTabItem(label.c_str(), nullptr, flags)) {
                active_ = i;
                ImGui::EndTabItem();
            }
        }
        if (ImGui::TabItemButton("+", ImGuiTabItemFlags_Trailing)) addBuild(Build{});
        ImGui::SetItemTooltip("New empty build");
        ImGui::EndTabBar();
    }

    BuildSlot& s = active();
    Build& b = s.build;
    char name[128];
    std::snprintf(name, sizeof name, "%s", b.name.c_str());
    if (ImGui::InputText("Name", name, sizeof name)) b.name = name;
    float budget = static_cast<float>(b.budgetUsd);
    if (ImGui::InputFloat("Budget $", &budget, 100, 500, "%.0f")) {
        b.budgetUsd = std::max(0.0f, budget);
        touch(s);
    }

    ImGui::SeparatorText("Parts");
    auto slotRow = [&](Category c, const std::string& id, int index) {
        ImGui::PushID(static_cast<int>(c) * 100 + index);
        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        if (ImGui::SmallButton(std::string(toString(c)).c_str())) catCategory_ = c;
        ImGui::SetItemTooltip("Browse %s in the catalog", std::string(pluralLabel(c)).c_str());
        ImGui::TableNextColumn();
        if (id.empty()) {
            if (c == Category::Cooler && s.sim.thermal.coolerName.size()) textColored(kMuted, s.sim.thermal.coolerName);
            else textColored(kMuted, "(empty)");
        } else {
            const PartBase* p = db_.part(c, id);
            text(partName(db_, c, id));
            if (p && ImGui::BeginItemTooltip()) {
                text(keySpecs(*p, c));
                textColored(dqColor(p->dq), std::format("Data: {}", toString(p->dq)));
                if (!p->dqNote.empty()) wrapped(p->dqNote);
                ImGui::EndTooltip();
            }
        }
        ImGui::TableNextColumn();
        if (const PartBase* p = id.empty() ? nullptr : db_.part(c, id)) text(money(p->price.usd));
        ImGui::TableNextColumn();
        if (!id.empty() && ImGui::SmallButton("x")) {
            if (c == Category::Memory) b.memory.erase(b.memory.begin() + index);
            else if (c == Category::Storage) b.storage.erase(b.storage.begin() + index);
            else b = RuleEngine::withPart(b, c, "");
            touch(s);
        }
        ImGui::PopID();
    };
    if (ImGui::BeginTable("slots", 4, ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingFixedFit)) {
        ImGui::TableSetupColumn("Slot");
        ImGui::TableSetupColumn("Part", ImGuiTableColumnFlags_WidthStretch);
        ImGui::TableSetupColumn("Price");
        ImGui::TableSetupColumn("");
        const Build snapshot = b;  // rows may edit the build
        slotRow(Category::Cpu, snapshot.cpu, 0);
        slotRow(Category::Cooler, snapshot.cooler, 0);
        slotRow(Category::Motherboard, snapshot.motherboard, 0);
        if (snapshot.memory.empty()) slotRow(Category::Memory, "", 0);
        for (size_t i = 0; i < snapshot.memory.size(); ++i) slotRow(Category::Memory, snapshot.memory[i], static_cast<int>(i));
        if (snapshot.storage.empty()) slotRow(Category::Storage, "", 0);
        for (size_t i = 0; i < snapshot.storage.size(); ++i) slotRow(Category::Storage, snapshot.storage[i], static_cast<int>(i));
        slotRow(Category::Gpu, snapshot.gpu, 0);
        slotRow(Category::Psu, snapshot.psu, 0);
        slotRow(Category::Case, snapshot.pcCase, 0);
        ImGui::EndTable();
    }
    int fans = b.extraFans;
    ImGui::SetNextItemWidth(100);
    if (ImGui::InputInt("Extra case fans", &fans)) {
        b.extraFans = std::clamp(fans, 0, 10);
        touch(s);
    }
    const char* radItems[] = {"auto", "top", "front", "side"};
    int rad = 0;
    for (int i = 0; i < 4; ++i)
        if (b.radiatorPosition == radItems[i]) rad = i;
    ImGui::SetNextItemWidth(100);
    if (ImGui::Combo("Radiator position", &rad, radItems, 4)) {
        b.radiatorPosition = radItems[rad];
        touch(s);
    }
    ImGui::Separator();
    text(std::format("Total {}", money(s.sim.cost.totalUsd)));
    if (s.sim.cost.overBudgetUsd > 0) {
        ImGui::SameLine();
        textColored(kRed, std::format("{} over budget", money(s.sim.cost.overBudgetUsd)));
    }

    // compatibility (FR-CMP)
    const int nErr = s.check.count(Severity::Error), nWarn = s.check.count(Severity::Warning);
    ImGui::SeparatorText("Compatibility");
    if (nErr == 0 && nWarn == 0) textColored(kGreen, "All checks pass.");
    else textColored(nErr ? kRed : kAmber, std::format("{} errors, {} warnings", nErr, nWarn));
    for (size_t i = 0; i < s.check.issues.size(); ++i) {
        const Issue& is = s.check.issues[i];
        ImGui::PushID(static_cast<int>(i));
        textColored(severityColor(is.severity), std::format("[{}] {}", is.ruleId, std::string(toString(is.severity))));
        ImGui::SameLine();
        wrapped(is.message);
        if (!is.fix.empty()) {
            ImGui::Indent();
            ImGui::PushStyleColor(ImGuiCol_Text, kMuted);
            wrapped("Fix: " + is.fix);
            ImGui::PopStyleColor();
            int shown = 0;
            for (const auto& sid : is.suggestions) {
                if (shown++ >= 3) break;
                const auto cat = categoryOf(db_, sid);
                if (!cat) continue;
                if (ImGui::SmallButton(std::format("Use {}##{}", partName(db_, *cat, sid), sid).c_str())) {
                    setPart(*cat, sid, false);
                }
                ImGui::SameLine();
            }
            ImGui::NewLine();
            ImGui::Unindent();
        }
        ImGui::PopID();
    }
    ImGui::End();
}

// ---------------------------------------------------------------------------------------------
void App::catalogPanel() {
    if (!ImGui::Begin(kWinCatalog)) {
        ImGui::End();
        return;
    }
    if (ImGui::BeginTabBar("cats")) {
        for (auto c : kAllCategories) {
            const ImGuiTabItemFlags f = (c == catCategory_ && ImGui::IsWindowAppearing()) ? ImGuiTabItemFlags_SetSelected : 0;
            if (ImGui::BeginTabItem(std::string(pluralLabel(c)).c_str(), nullptr, f)) {
                catCategory_ = c;
                ImGui::EndTabItem();
            }
        }
        ImGui::EndTabBar();
    }
    ImGui::SetNextItemWidth(220);
    ImGui::InputTextWithHint("##search", "search name or spec", catSearch_, sizeof catSearch_);
    ImGui::SameLine();
    ImGui::SetNextItemWidth(110);
    ImGui::InputFloat("Max $", &catMaxPrice_, 50, 200, "%.0f");
    ImGui::SameLine();
    ImGui::SetNextItemWidth(90);
    ImGui::Combo("Sort", &catSort_, "Price\0Performance\0Value\0");
    ImGui::SameLine();
    ImGui::Checkbox("Compatible only", &catCompatibleOnly_);

    // conflict cache: recomputed when the build or category changes
    BuildSlot& s = active();
    ConflictCache& cc = conflicts_[catCategory_];
    if (cc.revision != s.revision || cc.buildIndex != active_) {
        cc.byPart.clear();
        db_.forEach(catCategory_, [&](const PartBase& p) {
            cc.byPart[p.id] = rules_.conflictsIfAdded(s.build, catCategory_, p.id);
        });
        cc.revision = s.revision;
        cc.buildIndex = active_;
    }

    std::string needle = catSearch_;
    std::transform(needle.begin(), needle.end(), needle.begin(), [](unsigned char ch) { return std::tolower(ch); });
    std::vector<const PartBase*> rows;
    db_.forEach(catCategory_, [&](const PartBase& p) {
        if (catMaxPrice_ > 0 && p.price.usd > catMaxPrice_) return;
        if (catCompatibleOnly_ && !cc.byPart[p.id].empty()) return;
        if (!needle.empty()) {
            std::string hay = p.displayName() + " " + keySpecs(p, catCategory_);
            std::transform(hay.begin(), hay.end(), hay.begin(), [](unsigned char ch) { return std::tolower(ch); });
            if (hay.find(needle) == std::string::npos) return;
        }
        rows.push_back(&p);
    });
    const Category cat = catCategory_;
    std::stable_sort(rows.begin(), rows.end(), [&](const PartBase* x, const PartBase* y) {
        if (catSort_ == 1) return partScore(*x, cat) > partScore(*y, cat);
        if (catSort_ == 2)
            return partScore(*x, cat) / std::max(1.0, x->price.usd) > partScore(*y, cat) / std::max(1.0, y->price.usd);
        return x->price.usd < y->price.usd;
    });

    const bool multi = cat == Category::Memory || cat == Category::Storage;
    if (ImGui::BeginTable("catalog", 6,
                          ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollY | ImGuiTableFlags_Resizable |
                              ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_SizingFixedFit)) {
        ImGui::TableSetupScrollFreeze(0, 1);
        ImGui::TableSetupColumn("", ImGuiTableColumnFlags_WidthFixed, 18);
        ImGui::TableSetupColumn("Part", ImGuiTableColumnFlags_WidthFixed, 260);
        ImGui::TableSetupColumn("Specs", ImGuiTableColumnFlags_WidthStretch);
        ImGui::TableSetupColumn("Price");
        ImGui::TableSetupColumn("Data");
        ImGui::TableSetupColumn("");
        ImGui::TableHeadersRow();
        for (const PartBase* p : rows) {
            ImGui::PushID(p->id.c_str());
            ImGui::TableNextRow();
            const auto& conf = cc.byPart[p->id];
            ImGui::TableNextColumn();
            textColored(conf.empty() ? kGreen : kRed, conf.empty() ? "OK" : "!");
            if (!conf.empty() && ImGui::BeginItemTooltip()) {
                for (const auto& i : conf) textColored(kRed, std::format("[{}] {}", i.ruleId, i.message));
                ImGui::EndTooltip();
            }
            ImGui::TableNextColumn();
            if (!conf.empty()) ImGui::PushStyleColor(ImGuiCol_Text, kMuted);
            text(p->displayName());
            if (!conf.empty()) ImGui::PopStyleColor();
            ImGui::TableNextColumn();
            text(keySpecs(*p, cat));
            ImGui::TableNextColumn();
            text(money(p->price.usd));
            ImGui::SetItemTooltip("Street price on %s (%s)%s", p->price.asOf.c_str(), p->price.source.c_str(),
                                  p->msrpUsd > 0 ? std::format(", MSRP ${:.0f}", p->msrpUsd).c_str() : "");
            ImGui::TableNextColumn();
            textColored(dqColor(p->dq), std::string(toString(p->dq)));
            if (!p->estimatedFields.empty() && ImGui::BeginItemTooltip()) {
                text("Estimated fields:");
                for (const auto& f : p->estimatedFields) ImGui::BulletText("%s", f.c_str());
                if (!p->dqNote.empty()) wrapped(p->dqNote);
                ImGui::EndTooltip();
            }
            ImGui::TableNextColumn();
            if (ImGui::SmallButton(multi ? "Set" : "Use")) setPart(cat, p->id, false);
            if (multi) {
                ImGui::SameLine();
                if (ImGui::SmallButton("Add")) setPart(cat, p->id, true);
            }
            ImGui::PopID();
        }
        ImGui::EndTable();
    }
    ImGui::End();
}

// ---------------------------------------------------------------------------------------------
void App::resultsPanel() {
    if (!ImGui::Begin(kWinResults)) {
        ImGui::End();
        return;
    }
    BuildSlot& s = active();
    const SimResult& r = s.sim;
    if (!r.complete) {
        textColored(kAmber, "Incomplete build. Add these to simulate everything:");
        for (const auto& m : r.missing) ImGui::BulletText("%s", m.c_str());
        if (!s.build.cpu.empty()) textColored(kMuted, "Partial results below use the parts chosen so far.");
        ImGui::Separator();
    }
    if (s.build.cpu.empty()) {
        ImGui::End();
        return;
    }

    // headline
    const Scores& sc = r.scores;
    ImGui::PushStyleColor(ImGuiCol_Text, kAccent);
    text(std::format("{} tier  |  overall {:.0f}/100  |  {}", sc.tier, sc.overall, sc.targetResolution));
    ImGui::PopStyleColor();
    text(std::format("{}: {:.0f} fps avg ({:.0f} to {:.0f}), 1% low {:.0f}, {}-limited", scenarioLabel(sc_), r.suite.fps,
                     r.suite.fpsLo, r.suite.fpsHi, r.suite.low1, r.suite.limiter));
    if (sc_.frameGen > 1)
        text(std::format("With frame generation: {:.0f} fps shown, about {:.0f} ms latency", r.suite.displayedFps,
                         r.suite.frameGenLatencyMs));

    if (ImGui::BeginTable("scores", 2, ImGuiTableFlags_SizingStretchSame)) {
        ImGui::TableNextColumn();
        scoreBar("Gaming 1080p", sc.gaming[0]);
        scoreBar("Gaming 1440p", sc.gaming[1]);
        scoreBar("Gaming 4K", sc.gaming[2]);
        scoreBar("Workstation", sc.workstation);
        ImGui::TableNextColumn();
        scoreBar("Value", sc.value);
        scoreBar("Efficiency", sc.efficiency);
        scoreBar("Thermals", sc.thermals);
        scoreBar("Upgradeability", sc.upgradeability);
        ImGui::EndTable();
    }

    if (ImGui::BeginTabBar("results")) {
        if (ImGui::BeginTabItem("Games")) {
            // grouped horizontal bars: CPU limit, GPU limit, result per game (FR-PERF-3)
            const int n = static_cast<int>(r.games.size());
            std::vector<double> values(static_cast<size_t>(3 * n));
            std::vector<std::string> names(static_cast<size_t>(n));
            std::vector<const char*> labels(static_cast<size_t>(n));
            std::vector<double> ticks(static_cast<size_t>(n));
            double maxV = 60;
            for (int i = 0; i < n; ++i) {
                const auto& g = r.games[static_cast<size_t>(i)];
                values[static_cast<size_t>(i)] = g.cpuFps;
                values[static_cast<size_t>(n + i)] = g.gpuFps;
                values[static_cast<size_t>(2 * n + i)] = g.fps;
                names[static_cast<size_t>(i)] = g.name;
                ticks[static_cast<size_t>(i)] = i;
                maxV = std::max({maxV, g.fps, std::min(g.cpuFps, 600.0), std::min(g.gpuFps, 600.0)});
            }
            for (int i = 0; i < n; ++i) labels[static_cast<size_t>(i)] = names[static_cast<size_t>(i)].c_str();
            const float h = std::max(220.0f, 26.0f * static_cast<float>(n) + 60.0f);
            if (n > 0 && ImPlot::BeginPlot("##fps", ImVec2(-1, h), ImPlotFlags_NoMouseText | ImPlotFlags_NoBoxSelect)) {
                ImPlot::SetupAxes("fps", nullptr, 0, ImPlotAxisFlags_Invert);
                ImPlot::SetupAxisLimits(ImAxis_X1, 0, std::min(maxV * 1.08, 650.0), ImPlotCond_Always);
                ImPlot::SetupAxisLimits(ImAxis_Y1, -0.6, n - 0.4, ImPlotCond_Always);
                ImPlot::SetupAxisTicks(ImAxis_Y1, ticks.data(), n, labels.data());
                ImPlot::SetupLegend(ImPlotLocation_North, ImPlotLegendFlags_Outside | ImPlotLegendFlags_Horizontal);
                static const char* items[] = {"CPU limit", "GPU limit", "Result"};
                ImPlotSpec spec;
                spec.Flags = ImPlotBarGroupsFlags_Horizontal;
                ImPlot::PlotBarGroups(items, values.data(), 3, n, 0.75, 0, spec);
                ImPlot::EndPlot();
            }
            if (ImGui::BeginTable("games", 7, ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingFixedFit)) {
                for (const char* h2 : {"Game", "Avg fps", "Range", "1% low", "Limiter", "CPU / GPU limit", "Data"})
                    ImGui::TableSetupColumn(h2);
                ImGui::TableHeadersRow();
                for (const auto& g : r.games) {
                    ImGui::PushID(g.gameId.c_str());
                    ImGui::TableNextRow();
                    ImGui::TableNextColumn();
                    if (ImGui::TreeNodeEx(g.name.c_str(), ImGuiTreeNodeFlags_SpanAllColumns)) {
                        for (const auto& t : g.trace) {
                            ImGui::TableNextRow();
                            ImGui::TableNextColumn();
                            ImGui::TableSetColumnIndex(0);
                            ImGui::PushStyleColor(ImGuiCol_Text, kMuted);
                            ImGui::TextUnformatted(("   " + t).c_str());
                            ImGui::PopStyleColor();
                        }
                        ImGui::TreePop();
                        ImGui::PopID();
                        continue;
                    }
                    ImGui::TableNextColumn();
                    text(std::format("{:.0f}{}", g.fps, g.vramShort ? " (VRAM!)" : ""));
                    ImGui::TableNextColumn();
                    text(std::format("{:.0f}-{:.0f}", g.fpsLo, g.fpsHi));
                    ImGui::TableNextColumn();
                    text(std::format("{:.0f}", g.low1));
                    ImGui::TableNextColumn();
                    textColored(g.limiter == "GPU" ? kGreen : g.limiter == "CPU" ? kAmber : kAccent, g.limiter);
                    ImGui::TableNextColumn();
                    text(std::format("{:.0f} / {:.0f}", g.cpuFps, g.gpuFps));
                    ImGui::TableNextColumn();
                    textColored(dqColor(g.confidence), std::string(toString(g.confidence)));
                    ImGui::PopID();
                }
                ImGui::EndTable();
            }
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem("Power")) {
            const PowerResult& p = r.power;
            text(std::format("Gaming draw {:.0f} W, peak {:.0f} W, wall (gaming) {:.0f} W", p.gamingW, p.peakW,
                             p.wallGamingW));
            text(std::format("Minimum PSU {:.0f} W, chosen {:.0f} W", p.psuMinW, p.psuW));
            if (p.psuW > 0) {
                ImGui::PushStyleColor(ImGuiCol_PlotHistogram, p.peakLoad > 1.0 ? kRed : p.peakLoad > 0.8 ? kAmber : kGreen);
                ImGui::ProgressBar(static_cast<float>(std::min(1.0, p.peakLoad)), ImVec2(-FLT_MIN, 0),
                                   std::format("Peak load {:.0f}% of PSU", p.peakLoad * 100).c_str());
                ImGui::PopStyleColor();
            }
            text(std::format("{:.0f} kWh a year, about {} at ${:.2f}/kWh and {:.0f} h/day", p.yearlyKwh,
                             money(p.yearlyCostUsd), sc_.usdPerKwh, sc_.hoursPerDay));
            traceNode("How this was worked out", p.trace);
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem("Thermals & noise")) {
            const ThermalResult& t = r.thermal;
            text(std::format("Cooler: {} (Rth {:.3f} C/W), case adds {:.1f} C", t.coolerName, t.rth, t.caseRiseC));
            textColored(t.throttles ? kRed : kGreen,
                        std::format("CPU {:.0f} C under full load, {:.0f} C gaming", t.cpuTempLoadC, t.cpuTempGamingC));
            if (t.throttles)
                textColored(kAmber, std::format("Throttles: holds {:.0f} W, keeps {:.0f}% of multithread speed",
                                                t.sustainedPowerW, t.mtPerfFactor * 100));
            textColored(t.gpuHot ? kAmber : kGreen, std::format("GPU about {:.0f} C", t.gpuTempC));
            traceNode("Thermal working", t.trace);
            ImGui::Separator();
            text(std::format("Noise under gaming load: {:.0f} dBA ({})", r.noise.dba, r.noise.label));
            traceNode("Noise working", r.noise.trace);
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem("Storage & memory")) {
            const MemoryConfig& m = r.memory;
            text(std::format("{} GB in {} modules at {} MT/s CL{} ({:.1f} ns){}{}", m.totalGb, m.modules, m.effectiveMts,
                             m.cas, m.latencyNs, m.singleChannel ? ", single channel" : "",
                             m.twoDpc ? ", 2 DIMMs per channel" : ""));
            if (!m.profileAvailable) textColored(kAmber, "This board cannot run the kit's XMP/EXPO profile.");
            const StorageResult& st = r.storage;
            text(std::format("{} GB total, boot: {}, game loads x{:.2f} vs a PCIe 4.0 SSD", st.totalGb, st.bootClass,
                             st.loadMultiplier));
            if (!st.libraryFits) textColored(kAmber, std::format("A {:.0f} GB game library will not fit.", sc_.libraryGb));
            traceNode("Storage working", st.trace);
            text(std::format("Workstation: Cinebench-style MT {:.0f}, ST {:.0f}, render time x{:.2f} vs reference",
                             r.workstation.mtScore, r.workstation.stScore, r.workstation.renderTimeRel));
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem("Cost")) {
            const CostResult& c = r.cost;
            text(std::format("Total {}  |  {:.2f} $/fps  |  {:.3f} $/MT point", money(c.totalUsd), c.usdPerFps,
                             c.usdPerMtPoint));
            if (c.monthsAhead > 0)
                textColored(kAmber, std::format("Projected {} months ahead by the market trend; {} at today's prices.",
                                                c.monthsAhead, money(c.todayUsd)));
            const BuildPriceOutlook outlook = buildPriceOutlook(db_, s.build, 3);
            wrapped(outlook.summary);
            std::vector<const char*> labels;
            std::vector<double> vals;
            for (const auto& [k, v] : c.byCategory)
                if (v > 0) {
                    labels.push_back(k.c_str());
                    vals.push_back(v);
                }
            if (!vals.empty() && ImPlot::BeginPlot("##cost", ImVec2(-1, 260), ImPlotFlags_Equal | ImPlotFlags_NoMouseText)) {
                ImPlot::SetupAxes(nullptr, nullptr, ImPlotAxisFlags_NoDecorations, ImPlotAxisFlags_NoDecorations);
                ImPlot::SetupAxesLimits(0, 1, 0, 1, ImPlotCond_Always);
                ImPlot::SetupLegend(ImPlotLocation_East, ImPlotLegendFlags_Outside);
                ImPlot::PlotPieChart(labels.data(), vals.data(), static_cast<int>(vals.size()), 0.5, 0.5, 0.45, "$%.0f");
                ImPlot::EndPlot();
            }
            if (ImGui::BeginTable("costlines", 7, ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingFixedFit)) {
                for (const char* h2 : {"Category", "Part", "Price", "vs MSRP", "Price date", "Trend", ""})
                    ImGui::TableSetupColumn(h2);
                ImGui::TableHeadersRow();
                for (const auto& l : c.lines) {
                    ImGui::TableNextRow();
                    ImGui::TableNextColumn();
                    text(std::string(toString(l.category)));
                    ImGui::TableNextColumn();
                    text(l.name);
                    ImGui::TableNextColumn();
                    text(money(l.usd));
                    ImGui::TableNextColumn();
                    if (l.vsMsrp > 0)
                        textColored(l.vsMsrp > 1.15 ? kAmber : kMuted, std::format("{:+.0f}%", (l.vsMsrp - 1) * 100));
                    ImGui::TableNextColumn();
                    text(l.asOf);
                    ImGui::TableNextColumn();
                    const auto t = std::find_if(outlook.parts.begin(), outlook.parts.end(),
                                                [&](const PriceTrend& x) { return x.partId == l.id; });
                    if (t != outlook.parts.end()) {
                        const ImVec4 col = t->advice == PriceAdvice::BuyNow ? kAmber
                                           : t->advice == PriceAdvice::Wait ? kGreen
                                                                           : kMuted;
                        textColored(col, std::format("{:+.1f}%/mo {}", t->recentMonthlyPct, toString(t->advice)));
                        if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s\n%s", t->headline.c_str(), t->detail.c_str());
                    }
                    ImGui::TableNextColumn();
                    ImGui::PushID(l.id.c_str());
                    if (ImGui::SmallButton("History")) showPriceTrend(l.category, l.id);
                    ImGui::PopID();
                }
                ImGui::EndTable();
            }
            ImGui::EndTabItem();
        }
        ImGui::EndTabBar();
    }
    ImGui::End();
}

// ---------------------------------------------------------------------------------------------
void App::advisorPanel() {
    if (!ImGui::Begin(kWinAdvisor)) {
        ImGui::End();
        return;
    }
    BuildSlot& s = active();
    if (s.build.cpu.empty()) {
        textColored(kMuted, "Pick a CPU (or run Tools > Build wizard) to get advice.");
        ImGui::End();
        return;
    }
    ensureAdvice(s);
    const Advice& a = s.advice;
    ImGui::PushStyleColor(ImGuiCol_Text, kAccent);
    wrapped(a.verdict);
    ImGui::PopStyleColor();

    std::optional<Suggestion> toApply;
    auto list = [&](const char* title, const std::vector<Suggestion>& v, bool applyable) {
        ImGui::SeparatorText(title);
        if (v.empty()) textColored(kMuted, "Nothing to suggest.");
        for (size_t i = 0; i < v.size(); ++i) {
            const Suggestion& sg = v[i];
            ImGui::PushID(title);
            ImGui::PushID(static_cast<int>(i));
            ImGui::Bullet();
            ImGui::SameLine();
            wrapped(sg.title);
            ImGui::Indent();
            ImGui::PushStyleColor(ImGuiCol_Text, kMuted);
            wrapped(sg.detail);
            ImGui::PopStyleColor();
            if (applyable && !sg.partId.empty()) {
                if (ImGui::SmallButton("Apply")) toApply = sg;
                ImGui::SameLine();
                if (ImGui::SmallButton("Apply as new build")) {
                    Build nb = Advisor::apply(s.build, sg);
                    nb.name = s.build.name + " (upgraded)";
                    addBuild(std::move(nb));
                    status("Created a new build with the change. Compare them in the Compare tab.");
                    ImGui::PopID();
                    ImGui::PopID();
                    ImGui::Unindent();
                    return;
                }
            }
            ImGui::Unindent();
            ImGui::PopID();
            ImGui::PopID();
        }
    };
    list("Balance", a.balance, true);
    list("Best upgrades", a.upgrades, true);
    list("Savings", a.savings, true);
    if (toApply) {
        BuildSlot& cur = active();
        cur.build = Advisor::apply(cur.build, *toApply);
        touch(cur);
        status("Applied: " + toApply->title);
    }
    ImGui::End();
}

// ---------------------------------------------------------------------------------------------
void App::comparePanel() {
    if (!ImGui::Begin(kWinCompare)) {
        ImGui::End();
        return;
    }
    text("Compare up to 4 builds:");
    int picked = 0;
    for (auto& s : slots_) picked += s.inCompare;
    for (size_t i = 0; i < slots_.size(); ++i) {
        ImGui::SameLine();
        bool on = slots_[i].inCompare;
        ImGui::BeginDisabled(!on && picked >= 4);
        if (ImGui::Checkbox(std::format("{}##cmp{}", slots_[i].build.name, i).c_str(), &on)) slots_[i].inCompare = on;
        ImGui::EndDisabled();
    }
    std::vector<BuildSlot*> sel;
    for (auto& s : slots_)
        if (s.inCompare) sel.push_back(&s);
    if (sel.size() < 2) {
        textColored(kMuted, "Tick at least two builds.");
        ImGui::End();
        return;
    }
    const BuildSlot& base = *sel.front();
    for (size_t i = 1; i < sel.size(); ++i)
        wrapped(diffSummary(db_, base.build, base.sim, sel[i]->build, sel[i]->sim, sc_));

    // suite fps by resolution, grouped bars
    const int nb = static_cast<int>(sel.size());
    std::vector<std::string> names;
    std::vector<const char*> labels;
    std::vector<double> values;
    for (auto* s : sel) names.push_back(s->build.name);
    for (auto& n : names) labels.push_back(n.c_str());
    for (auto* s : sel)
        for (double v : s->sim.suiteFpsByRes) values.push_back(v);
    if (ImPlot::BeginPlot("Suite average fps by resolution", ImVec2(-1, 240), ImPlotFlags_NoMouseText)) {
        static const char* resLabels[] = {"1080p", "1440p", "4K"};
        static const double resTicks[] = {0, 1, 2};
        ImPlot::SetupAxes(nullptr, "fps", 0, ImPlotAxisFlags_AutoFit);
        ImPlot::SetupAxisTicks(ImAxis_X1, resTicks, 3, resLabels);
        ImPlot::SetupAxisLimits(ImAxis_X1, -0.5, 2.5, ImPlotCond_Always);
        ImPlot::SetupLegend(ImPlotLocation_NorthEast);
        ImPlot::PlotBarGroups(labels.data(), values.data(), nb, 3, 0.8);
        ImPlot::EndPlot();
    }

    struct Row {
        const char* label;
        std::function<std::string(const BuildSlot&)> fn;
        std::function<double(const BuildSlot&)> key;  // higher is better; nullptr = no highlight
    };
    const std::vector<Row> rowsSpec = {
        {"Price", [](const BuildSlot& s) { return money(s.sim.cost.totalUsd); },
         [](const BuildSlot& s) { return -s.sim.cost.totalUsd; }},
        {"Tier", [](const BuildSlot& s) { return s.sim.scores.tier; }, nullptr},
        {"Overall score", [](const BuildSlot& s) { return std::format("{:.0f}", s.sim.scores.overall); },
         [](const BuildSlot& s) { return s.sim.scores.overall; }},
        {"Avg fps (scenario)", [](const BuildSlot& s) { return std::format("{:.0f}", s.sim.suite.fps); },
         [](const BuildSlot& s) { return s.sim.suite.fps; }},
        {"1% low", [](const BuildSlot& s) { return std::format("{:.0f}", s.sim.suite.low1); },
         [](const BuildSlot& s) { return s.sim.suite.low1; }},
        {"Limiter", [](const BuildSlot& s) { return s.sim.suite.limiter; }, nullptr},
        {"$ per fps", [](const BuildSlot& s) { return std::format("{:.2f}", s.sim.cost.usdPerFps); },
         [](const BuildSlot& s) { return -s.sim.cost.usdPerFps; }},
        {"Workstation score", [](const BuildSlot& s) { return std::format("{:.0f}", s.sim.scores.workstation); },
         [](const BuildSlot& s) { return s.sim.scores.workstation; }},
        {"Gaming power", [](const BuildSlot& s) { return std::format("{:.0f} W", s.sim.power.gamingW); },
         [](const BuildSlot& s) { return -s.sim.power.gamingW; }},
        {"PSU (min)", [](const BuildSlot& s) { return std::format("{:.0f} W ({:.0f})", s.sim.power.psuW, s.sim.power.psuMinW); },
         nullptr},
        {"CPU load temp", [](const BuildSlot& s) { return std::format("{:.0f} C", s.sim.thermal.cpuTempLoadC); },
         [](const BuildSlot& s) { return -s.sim.thermal.cpuTempLoadC; }},
        {"Noise", [](const BuildSlot& s) { return std::format("{:.0f} dBA", s.sim.noise.dba); },
         [](const BuildSlot& s) { return -s.sim.noise.dba; }},
        {"Yearly energy", [](const BuildSlot& s) { return money(s.sim.power.yearlyCostUsd); },
         [](const BuildSlot& s) { return -s.sim.power.yearlyCostUsd; }},
        {"Compatibility",
         [](const BuildSlot& s) {
             return std::format("{} err / {} warn", s.check.count(Severity::Error), s.check.count(Severity::Warning));
         },
         [](const BuildSlot& s) { return -static_cast<double>(s.check.count(Severity::Error)); }},
    };
    if (ImGui::BeginTable("cmp", nb + 1, ImGuiTableFlags_RowBg | ImGuiTableFlags_Borders)) {
        ImGui::TableSetupColumn("");
        for (auto* s : sel) ImGui::TableSetupColumn(s->build.name.c_str());
        ImGui::TableHeadersRow();
        for (const auto& row : rowsSpec) {
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            text(row.label);
            double best = -1e18;
            if (row.key)
                for (auto* s : sel) best = std::max(best, row.key(*s));
            for (auto* s : sel) {
                ImGui::TableNextColumn();
                const bool isBest = row.key && std::abs(row.key(*s) - best) < 1e-9;
                if (isBest) textColored(kGreen, row.fn(*s));
                else text(row.fn(*s));
            }
        }
        for (auto c : kAllCategories) {
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            textColored(kMuted, std::string(toString(c)));
            for (auto* s : sel) {
                ImGui::TableNextColumn();
                const Build& b = s->build;
                std::string v;
                switch (c) {
                case Category::Cpu: v = partName(db_, c, b.cpu); break;
                case Category::Gpu: v = partName(db_, c, b.gpu); break;
                case Category::Motherboard: v = partName(db_, c, b.motherboard); break;
                case Category::Memory: v = b.memory.empty() ? "" : partName(db_, c, b.memory.front()); break;
                case Category::Storage: v = b.storage.empty() ? "" : partName(db_, c, b.storage.front()); break;
                case Category::Psu: v = partName(db_, c, b.psu); break;
                case Category::Case: v = partName(db_, c, b.pcCase); break;
                case Category::Cooler: v = b.cooler.empty() ? s->sim.thermal.coolerName : partName(db_, c, b.cooler); break;
                }
                // highlight parts that differ from the first build
                const bool differs = s != sel.front() && [&] {
                    const Build& a = sel.front()->build;
                    switch (c) {
                    case Category::Cpu: return a.cpu != b.cpu;
                    case Category::Gpu: return a.gpu != b.gpu;
                    case Category::Motherboard: return a.motherboard != b.motherboard;
                    case Category::Memory: return a.memory != b.memory;
                    case Category::Storage: return a.storage != b.storage;
                    case Category::Psu: return a.psu != b.psu;
                    case Category::Case: return a.pcCase != b.pcCase;
                    case Category::Cooler: return a.cooler != b.cooler;
                    }
                    return false;
                }();
                if (differs) textColored(kAmber, v);
                else text(v);
            }
        }
        ImGui::EndTable();
    }
    ImGui::End();
}

// ---------------------------------------------------------------------------------------------
void App::wizardPopup() {
    if (openWizard_) {
        ImGui::OpenPopup("Build wizard");
        openWizard_ = false;
        wizardRan_ = false;
    }
    ImGui::SetNextWindowSize(ImVec2(560, 0), ImGuiCond_Appearing);
    if (!ImGui::BeginPopupModal("Build wizard", nullptr)) return;
    text("Answer four questions and ssembl picks a complete, compatible build.");
    float budget = static_cast<float>(wizardIn_.budgetUsd);
    if (ImGui::SliderFloat("Budget ($)", &budget, 600, 6000, "%.0f")) wizardIn_.budgetUsd = budget;
    int use = static_cast<int>(wizardIn_.use);
    ImGui::Combo("Main use", &use, kWorkloadItems);
    wizardIn_.use = static_cast<Workload>(use);
    int res = static_cast<int>(wizardIn_.res);
    ImGui::Combo("Monitor", &res, kResItems);
    wizardIn_.res = static_cast<Resolution>(res);
    ImGui::Checkbox("Small form factor", &wizardIn_.smallFormFactor);
    ImGui::SameLine();
    ImGui::Checkbox("Quiet matters", &wizardIn_.quiet);
    if (ImGui::Button("Find build")) {
        wizardOut_ = runWizard(db_, wizardIn_);
        wizardRan_ = true;
    }
    if (wizardRan_) {
        ImGui::Separator();
        if (!wizardOut_.found) textColored(kRed, "No valid build fits that budget. Try a higher budget.");
        for (const auto& line : wizardOut_.explanation) wrapped(line);
        if (wizardOut_.found && ImGui::Button("Add to workspace")) {
            addBuild(wizardOut_.build);
            sc_.res = wizardIn_.res;
            sc_.workload = wizardIn_.use;
            resimulateAll();
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
    }
    if (ImGui::Button("Close")) ImGui::CloseCurrentPopup();
    ImGui::EndPopup();
}

void App::openOptimizer(bool run) {
    openOptimizer_ = true;
    if (!optRan_ && active().build.budgetUsd > 0) optIn_.budgetUsd = active().build.budgetUsd;
    if (run) runOptimizer();
}

void App::runOptimizer() {
    const Build& cur = active().build;
    optIn_.scenario = sc_;
    optIn_.require.clear();
    if (optKeepCpu_) optIn_.require[Category::Cpu] = cur.cpu;
    if (optKeepGpu_) optIn_.require[Category::Gpu] = cur.gpu;
    if (optKeepCase_) optIn_.require[Category::Case] = cur.pcCase;
    static const char* cpuBrands[] = {"", "AMD", "Intel"};
    static const char* gpuBrands[] = {"", "NVIDIA", "AMD", "Intel"};
    static const int mems[] = {0, 16, 32, 64, 96};
    static const int drives[] = {0, 1000, 2000, 4000};
    optIn_.cpuBrand = cpuBrands[optCpuBrand_];
    optIn_.gpuBrand = gpuBrands[optGpuBrand_];
    optIn_.minMemoryGb = mems[optMem_];
    optIn_.minStorageGb = drives[optDrive_];
    optIn_.runnersUp = 3;
    optOut_ = optimize(db_, optIn_);
    optRan_ = true;
}

void App::optimizerPopup() {
    if (openOptimizer_) {
        ImGui::OpenPopup("Budget optimizer");
        openOptimizer_ = false;
    }
    ImGui::SetNextWindowSize(ImVec2(760, 0), ImGuiCond_Appearing);
    if (!ImGui::BeginPopupModal("Budget optimizer", nullptr)) return;
    wrapped(std::format("Finds the build with the best {} score at the current scenario ({} {}{}) within the budget "
                        "and constraints. Change resolution, quality or workload in the Scenario bar.",
                        toString(sc_.workload), toString(sc_.res), toString(sc_.quality),
                        sc_.rayTracing ? ", ray tracing" : ""));
    float budget = static_cast<float>(optIn_.budgetUsd);
    if (ImGui::SliderFloat("Budget ($)", &budget, 600, 8000, "%.0f")) optIn_.budgetUsd = budget;

    const Build& cur = active().build;
    auto keep = [&](const char* label, bool* v, const std::string& id, Category c) {
        ImGui::BeginDisabled(id.empty());
        const PartBase* p = id.empty() ? nullptr : db_.part(c, id);
        ImGui::Checkbox(std::format("Keep {}{}{}", label, p ? ": " : "", p ? p->model : "").c_str(), v);
        ImGui::EndDisabled();
        if (id.empty()) *v = false;
    };
    keep("CPU", &optKeepCpu_, cur.cpu, Category::Cpu);
    ImGui::SameLine();
    keep("GPU", &optKeepGpu_, cur.gpu, Category::Gpu);
    ImGui::SameLine();
    keep("case", &optKeepCase_, cur.pcCase, Category::Case);

    ImGui::SetNextItemWidth(140);
    ImGui::Combo("CPU brand", &optCpuBrand_, "Any\0AMD\0Intel\0");
    ImGui::SameLine();
    ImGui::SetNextItemWidth(140);
    ImGui::Combo("GPU brand", &optGpuBrand_, "Any\0NVIDIA\0AMD\0Intel\0");
    ImGui::SetNextItemWidth(140);
    ImGui::Combo("Memory at least", &optMem_, "Auto\00016 GB\00032 GB\00064 GB\00096 GB\0");
    ImGui::SameLine();
    ImGui::SetNextItemWidth(140);
    ImGui::Combo("OS drive at least", &optDrive_, "Auto\0001 TB\0002 TB\0004 TB\0");
    float noise = static_cast<float>(optIn_.maxNoiseDba), power = static_cast<float>(optIn_.maxPeakPowerW);
    ImGui::SetNextItemWidth(200);
    if (ImGui::SliderFloat("Max noise", &noise, 0, 50, noise > 0 ? "%.0f dBA" : "any")) optIn_.maxNoiseDba = noise;
    ImGui::SameLine();
    ImGui::SetNextItemWidth(200);
    if (ImGui::SliderFloat("Max peak power", &power, 0, 1000, power > 0 ? "%.0f W" : "any"))
        optIn_.maxPeakPowerW = power;
    ImGui::Checkbox("Small form factor", &optIn_.smallFormFactor);
    ImGui::SameLine();
    ImGui::Checkbox("Prefer quiet", &optIn_.preferQuiet);
    ImGui::SameLine();
    bool igpu = !optIn_.requireGpu;
    if (ImGui::Checkbox("Allow integrated graphics", &igpu)) optIn_.requireGpu = !igpu;

    if (ImGui::Button("Optimize")) runOptimizer();
    if (optRan_) {
        ImGui::Separator();
        if (!optOut_.found) textColored(kRed, "No build meets these constraints.");
        for (const auto& line : optOut_.explanation) wrapped(line);
        if (optOut_.found) {
            textColored(kMuted, "What limits it:");
            for (const auto& l : optOut_.limits) wrapped("  - " + l);
            std::vector<const OptimizeCandidate*> rows{&optOut_.best};
            for (const auto& a : optOut_.runnersUp) rows.push_back(&a);
            if (ImGui::BeginTable("opt", 7, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerH)) {
                ImGui::TableSetupColumn("CPU");
                ImGui::TableSetupColumn("GPU");
                ImGui::TableSetupColumn("Total", ImGuiTableColumnFlags_WidthFixed, 70);
                ImGui::TableSetupColumn("Score", ImGuiTableColumnFlags_WidthFixed, 50);
                ImGui::TableSetupColumn("fps", ImGuiTableColumnFlags_WidthFixed, 40);
                ImGui::TableSetupColumn("dBA", ImGuiTableColumnFlags_WidthFixed, 40);
                ImGui::TableSetupColumn("", ImGuiTableColumnFlags_WidthFixed, 50);
                ImGui::TableHeadersRow();
                for (size_t i = 0; i < rows.size(); ++i) {
                    const OptimizeCandidate& c = *rows[i];
                    const Cpu* cpu = db_.cpu(c.build.cpu);
                    const Gpu* gpu = db_.gpu(c.build.gpu);
                    ImGui::PushID(static_cast<int>(i));
                    ImGui::TableNextRow();
                    ImGui::TableNextColumn();
                    if (i == 0) textColored(kGreen, cpu ? cpu->model : "?");
                    else text(cpu ? cpu->model : "?");
                    ImGui::TableNextColumn();
                    text(gpu ? gpu->model : "Integrated graphics");
                    ImGui::TableNextColumn();
                    text(std::format("${:.0f}", c.totalUsd));
                    ImGui::TableNextColumn();
                    textColored(scoreColor(c.targetScore), std::format("{:.0f}", c.targetScore));
                    ImGui::TableNextColumn();
                    text(std::format("{:.0f}", c.suiteFps));
                    ImGui::TableNextColumn();
                    text(std::format("{:.0f}", c.noiseDba));
                    ImGui::TableNextColumn();
                    if (ImGui::SmallButton("Add")) {
                        addBuild(c.build);
                        status("Added " + c.build.name);
                    }
                    ImGui::PopID();
                }
                ImGui::EndTable();
            }
            if (ImGui::Button("Add all and compare")) {
                std::vector<size_t> ids;
                for (const auto* c : rows) {
                    if (ids.size() == 4) break;
                    addBuild(c->build);
                    ids.push_back(slots_.size() - 1);
                }
                setCompare(ids);
                ImGui::CloseCurrentPopup();
            }
            ImGui::SameLine();
        }
    }
    if (ImGui::Button("Close")) ImGui::CloseCurrentPopup();
    ImGui::EndPopup();
}

void App::showPriceTrend(Category c, const std::string& partId) {
    showPrices_ = true;
    priceCat_ = c;
    pricePart_ = partId;
    focusPrices_ = true;
}

void App::pricesWindow() {
    if (!showPrices_) return;
    ImGui::SetNextWindowSize(ImVec2(980, 560), ImGuiCond_FirstUseEver);
    if (focusPrices_) {
        ImGui::SetNextWindowFocus();
        focusPrices_ = false;
    }
    if (!ImGui::Begin(kWinPrices, &showPrices_)) {
        ImGui::End();
        return;
    }
    // market overview line for the category
    int cat = static_cast<int>(priceCat_);
    ImGui::SetNextItemWidth(160);
    if (ImGui::Combo("Category", &cat, "CPU\0GPU\0Motherboard\0Memory\0Storage\0PSU\0Case\0Cooler\0")) {
        priceCat_ = static_cast<Category>(cat);
        pricePart_.clear();
    }
    ImGui::SameLine();
    ImGui::SetNextItemWidth(160);
    ImGui::SliderInt("Forecast", &priceMonths_, 1, 12, "%d months");
    if (auto it = db_.priceHistory.markets.find(priceCat_); it != db_.priceHistory.markets.end()) {
        const PriceMarket& m = it->second;
        textColored(m.monthlyPct >= 2 ? kAmber : m.monthlyPct <= -2 ? kGreen : kMuted,
                    std::format("{} market: {:+.1f}% a month, {}.", toString(priceCat_), m.monthlyPct, m.outlook));
        ImGui::SameLine();
        wrapped(m.note);
    }

    // part list
    std::vector<PriceTrend> trends;
    db_.forEach(priceCat_, [&](const PartBase& p) { trends.push_back(priceTrend(db_, priceCat_, p, priceMonths_)); });
    if (pricePart_.empty() && !trends.empty()) pricePart_ = trends.front().partId;
    ImGui::BeginChild("partlist", ImVec2(360, 0), ImGuiChildFlags_Borders | ImGuiChildFlags_ResizeX);
    if (ImGui::BeginTable("trendlist", 3, ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingStretchProp)) {
        ImGui::TableSetupColumn("Part");
        ImGui::TableSetupColumn("Now", ImGuiTableColumnFlags_WidthFixed, 60);
        ImGui::TableSetupColumn("x MSRP", ImGuiTableColumnFlags_WidthFixed, 50);
        ImGui::TableHeadersRow();
        for (const auto& t : trends) {
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            if (ImGui::Selectable(t.name.c_str(), t.partId == pricePart_, ImGuiSelectableFlags_SpanAllColumns))
                pricePart_ = t.partId;
            ImGui::TableNextColumn();
            text(money(t.currentUsd));
            ImGui::TableNextColumn();
            if (t.vsMsrp > 0) textColored(t.vsMsrp >= 1.3 ? kAmber : kMuted, std::format("{:.2f}", t.vsMsrp));
        }
        ImGui::EndTable();
    }
    ImGui::EndChild();
    ImGui::SameLine();

    ImGui::BeginChild("trend", ImVec2(0, 0));
    const auto it = std::find_if(trends.begin(), trends.end(), [&](const PriceTrend& t) { return t.partId == pricePart_; });
    if (it != trends.end()) {
        const PriceTrend& t = *it;
        const ImVec4 col = t.advice == PriceAdvice::BuyNow ? kAmber : t.advice == PriceAdvice::Wait ? kGreen : kAccent;
        textColored(col, t.name + ": " + t.headline);
        wrapped(t.detail);
        auto secs = [](const std::string& d) { return static_cast<double>(daysFromIso(d).value_or(0)) * 86400.0; };
        std::vector<double> hx, hy, fx, fy;
        for (const auto& p : t.points) {
            hx.push_back(secs(p.date));
            hy.push_back(p.usd);
        }
        fx.push_back(hx.back());
        fy.push_back(hy.back());
        for (const auto& p : t.forecast) {
            fx.push_back(secs(p.date));
            fy.push_back(p.usd);
        }
        if (ImPlot::BeginPlot("##pricehistory", ImVec2(-1, 300), ImPlotFlags_NoMouseText)) {
            ImPlot::SetupAxes(nullptr, "USD", ImPlotAxisFlags_AutoFit, ImPlotAxisFlags_AutoFit);
            ImPlot::SetupAxisScale(ImAxis_X1, ImPlotScale_Time);
            ImPlot::SetupAxisFormat(ImAxis_Y1, "$%.0f");
            ImPlot::SetupLegend(ImPlotLocation_NorthWest);
            ImPlotSpec hs;
            hs.Marker = ImPlotMarker_Circle;
            hs.LineWeight = 2;
            hs.LineColor = kAccent;
            ImPlot::PlotLine("Price", hx.data(), hy.data(), static_cast<int>(hx.size()), hs);
            ImPlotSpec fs;
            fs.LineColor = kAmber;
            fs.LineWeight = 2;
            fs.Marker = ImPlotMarker_Square;
            fs.MarkerSize = 3;
            ImPlot::PlotLine("Forecast (market trend)", fx.data(), fy.data(), static_cast<int>(fx.size()), fs);
            if (t.msrpUsd > 0) {
                ImPlotSpec ms;
                ms.LineColor = kMuted;
                ms.Flags = ImPlotInfLinesFlags_Horizontal;
                ImPlot::PlotInfLines("Launch MSRP", &t.msrpUsd, 1, ms);
            }
            ImPlot::EndPlot();
        }
        if (ImGui::BeginTable("points", 4, ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingFixedFit)) {
            for (const char* h : {"Date", "Price", "Kind", "Source"}) ImGui::TableSetupColumn(h);
            ImGui::TableHeadersRow();
            for (const auto& p : t.points) {
                ImGui::TableNextRow();
                ImGui::TableNextColumn();
                text(p.date);
                ImGui::TableNextColumn();
                text(money(p.usd));
                ImGui::TableNextColumn();
                text(p.kind);
                ImGui::TableNextColumn();
                text(p.source);
            }
            ImGui::EndTable();
        }
        if (!t.recentFromData)
            textColored(kMuted, "No earlier street price for this part: the trend shown is the market's.");
    }
    ImGui::EndChild();
    ImGui::End();
}

void App::aboutPopup() {
    if (openAbout_) {
        ImGui::OpenPopup("About ssembl");
        openAbout_ = false;
    }
    if (!ImGui::BeginPopupModal("About ssembl", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) return;
    textColored(kAccent, "ssembl " SSEMBL_VERSION);
    text("PC build simulator: compatibility, frame rates, power, thermals, noise and cost.");
    text(std::format("Catalog prices as of {}. Data folder: {}", db_.pricesAsOf, db_.dataDir.string()));
    text("Formulas: docs/models.md. Sources: data/SOURCES.md. MIT License.");
    textColored(kMuted, "Estimates are marked in the Data column and widen the fps range shown.");
    if (ImGui::Button("Close")) ImGui::CloseCurrentPopup();
    ImGui::EndPopup();
}

void App::filePopup() {
    if (openFile_) {
        ImGui::OpenPopup("File");
        openFile_ = false;
    }
    ImGui::SetNextWindowSize(ImVec2(560, 0), ImGuiCond_Appearing);
    if (!ImGui::BeginPopupModal("File", nullptr)) return;
    const char* what = "";
    switch (fileAction_) {
    case FileAction::Open: what = "Open a .ssembl file (adds its builds to the workspace)"; break;
    case FileAction::Save: what = "Save every build in the workspace to a .ssembl file"; break;
    case FileAction::ExportMd: what = "Export a Markdown report of the compared builds"; break;
    case FileAction::ExportHtml: what = "Export an HTML report (with charts) of the compared builds"; break;
    case FileAction::ExportCsv: what = "Export the parts list of every build as CSV"; break;
    case FileAction::None: break;
    }
    text(what);
    ImGui::SetNextItemWidth(-FLT_MIN);
    const bool enter = ImGui::InputText("##path", filePath_, sizeof filePath_, ImGuiInputTextFlags_EnterReturnsTrue);
    if (ImGui::Button("OK") || enter) {
        const std::string path = filePath_;
        try {
            std::vector<Build> all;
            for (auto& s : slots_) all.push_back(s.build);
            std::vector<BuildReport> reports;
            if (fileAction_ == FileAction::ExportMd || fileAction_ == FileAction::ExportHtml) {
                for (auto& s : slots_)
                    if (s.inCompare) reports.push_back(makeReport(db_, s.build, sc_, true));
                if (reports.empty()) reports.push_back(makeReport(db_, active().build, sc_, true));
            }
            auto write = [&](const std::string& textOut) {
                std::ofstream f(path, std::ios::binary);
                if (!f) throw std::runtime_error("cannot write " + path);
                f << textOut;
            };
            switch (fileAction_) {
            case FileAction::Open: {
                auto loaded = loadBuildFile(path);
                for (auto& b : loaded) addBuild(std::move(b));
                status(std::format("Opened {} builds from {}", loaded.size(), path));
                break;
            }
            case FileAction::Save:
                saveBuildFile(path, all);
                status("Saved " + path);
                break;
            case FileAction::ExportMd: write(toMarkdown(db_, reports, sc_)); status("Wrote " + path); break;
            case FileAction::ExportHtml: write(toHtml(db_, reports, sc_)); status("Wrote " + path); break;
            case FileAction::ExportCsv: write(partsCsv(db_, all)); status("Wrote " + path); break;
            case FileAction::None: break;
            }
        } catch (const std::exception& e) {
            status(std::string("Error: ") + e.what());
        }
        ImGui::CloseCurrentPopup();
    }
    ImGui::SameLine();
    if (ImGui::Button("Cancel")) ImGui::CloseCurrentPopup();
    ImGui::EndPopup();
}

}  // namespace ssembl::gui

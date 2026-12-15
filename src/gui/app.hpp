// ssembl-gui: application state and panels (PRD section 7, plan M4).
#pragma once

#include <map>
#include <string>
#include <vector>

#include "ssembl/advisor.hpp"
#include "ssembl/catalog.hpp"
#include "ssembl/optimizer.hpp"
#include "ssembl/prices.hpp"
#include "ssembl/report.hpp"

namespace ssembl::gui {

/// One build in the workspace, with its cached results.
struct BuildSlot {
    Build build;
    CheckResult check;
    SimResult sim;
    Advice advice;
    bool adviceReady = false;
    bool inCompare = false;
    unsigned revision = 0;  ///< bumped on every edit; drives the caches
};

class App {
public:
    explicit App(Database db);

    /// Draws one frame of UI. Returns false when the user asked to quit.
    bool frame();

    /// Pre-fills the workspace with presets (used on first start and for screenshots).
    void loadPresetsIntoWorkspace(size_t maxCount);
    void selectBuild(size_t i);
    void setCompare(const std::vector<size_t>& ids);
    /// Show the Price trends window on a part (screenshots and the Cost tab's links).
    void showPriceTrend(Category c, const std::string& partId);
    /// Open Tools > Budget optimizer, optionally running it with the current settings (screenshots).
    void openOptimizer(bool run);

private:
    // panels
    void menuBar();
    void scenarioPanel();
    void buildsPanel();
    void catalogPanel();
    void resultsPanel();
    void advisorPanel();
    void comparePanel();
    void wizardPopup();
    void optimizerPopup();
    void pricesWindow();
    void runOptimizer();
    void filePopup();
    void aboutPopup();
    void setupDockLayout(unsigned dockId);

    // helpers
    BuildSlot& active() { return slots_[active_]; }
    void touch(BuildSlot& s);       ///< mark a build edited, re-simulate
    void resimulateAll();           ///< scenario changed
    void ensureAdvice(BuildSlot& s);
    void setPart(Category c, const std::string& id, bool add);
    void addBuild(Build b);
    void status(std::string msg);

    Database db_;
    Simulator sim_;
    RuleEngine rules_;
    Advisor advisor_;
    Scenario sc_;
    std::vector<Build> presets_;

    std::vector<BuildSlot> slots_;
    size_t active_ = 0;

    // catalog state
    Category catCategory_ = Category::Cpu;
    char catSearch_[96] = "";
    float catMaxPrice_ = 0;
    bool catCompatibleOnly_ = false;
    int catSort_ = 0;  // 0 price, 1 perf, 2 value
    struct ConflictCache {
        unsigned revision = ~0u;
        size_t buildIndex = ~size_t{0};
        std::map<std::string, std::vector<Issue>> byPart;
    };
    std::map<Category, ConflictCache> conflicts_;

    // scenario game picks (index aligned with db_.games)
    std::vector<char> gamePicked_;

    // popups
    bool openWizard_ = false;
    WizardInput wizardIn_;
    WizardResult wizardOut_;
    bool wizardRan_ = false;
    bool openOptimizer_ = false;
    OptimizeInput optIn_;
    OptimizeResult optOut_;
    bool optRan_ = false;
    bool optKeepCpu_ = false, optKeepGpu_ = false, optKeepCase_ = false;
    int optCpuBrand_ = 0, optGpuBrand_ = 0, optMem_ = 0, optDrive_ = 0;
    enum class FileAction { None, Open, Save, ExportMd, ExportHtml, ExportCsv };
    FileAction fileAction_ = FileAction::None;
    bool openFile_ = false;
    bool openAbout_ = false;
    bool showPrices_ = false;
    bool focusPrices_ = false;
    Category priceCat_ = Category::Gpu;
    std::string pricePart_;
    int priceMonths_ = 6;
    char filePath_[512] = "";

    std::string statusMsg_;
    double statusUntil_ = 0;
    bool layoutDone_ = false;
    bool forceLayout_ = false;
    bool quit_ = false;
};

}  // namespace ssembl::gui

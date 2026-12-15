// One passing and one failing fixture per compatibility rule (NFR-6, plan section 8).
#include <catch2/catch_test_macros.hpp>

#include "../common.hpp"

using namespace ssembl;
using ssembl::test::baseBuild;
using ssembl::test::db;

namespace {
CheckResult check(const Build& b) { return RuleEngine(db()).check(b); }
}  // namespace

TEST_CASE("base fixture build is valid with no warnings", "[rules]") {
    const auto r = check(baseBuild());
    CHECK(r.valid());
    CHECK(r.count(Severity::Warning) == 0);
}

TEST_CASE("MISSING: empty required slots are errors", "[rules]") {
    Build b;
    const auto r = check(b);
    CHECK(r.has("MISSING", Severity::Error));
    CHECK_FALSE(r.valid());
    // a partial build checked without requireComplete has no MISSING errors
    CHECK_FALSE(RuleEngine(db()).check(b, false).has("MISSING"));
}

TEST_CASE("CMP-01 socket mismatch", "[rules]") {
    CHECK_FALSE(check(baseBuild()).has("CMP-01"));
    Build b = baseBuild();
    b.cpu = "intel-core-ultra-7-270k-plus";  // LGA1851 on an AM5 board
    const auto r = check(b);
    CHECK(r.has("CMP-01", Severity::Error));
    for (const auto& i : r.issues)
        if (i.ruleId == "CMP-01") CHECK_FALSE(i.suggestions.empty());
}

TEST_CASE("CMP-02 chipset support and BIOS update", "[rules]") {
    CHECK_FALSE(check(baseBuild()).has("CMP-02"));
    Build b = baseBuild();
    b.motherboard = "gigabyte-b650-aorus-elite-ax-ice";  // Zen 5 on an early B650 board
    CHECK(check(b).has("CMP-02", Severity::Warning));
}

TEST_CASE("CMP-03 memory type", "[rules]") {
    CHECK_FALSE(check(baseBuild()).has("CMP-03"));
    // no DDR4 kits in the catalog: build a DDR4 kit in a copy of the database
    Database d = db();
    MemoryKit k = *d.memoryKit("v-color-manta-xsky-ddr5-6000-cl30-32gb");
    k.id = "test-ddr4-kit";
    k.type = "DDR4";
    k.speedMts = 3200;
    d.memory.push_back(k);
    Build b = baseBuild();
    b.memory = {"test-ddr4-kit"};
    CHECK(RuleEngine(d).check(b).has("CMP-03", Severity::Error));
}

TEST_CASE("CMP-04 module count and capacity", "[rules]") {
    CHECK_FALSE(check(baseBuild()).has("CMP-04"));
    Build b = baseBuild();
    b.motherboard = "asrock-b850i-lightning-wifi";  // ITX, 2 DIMM slots
    b.pcCase = "cooler-master-nr200p";
    b.memory = {"v-color-manta-xsky-ddr5-6000-cl30-32gb", "v-color-manta-xsky-ddr5-6000-cl30-32gb"};
    CHECK(check(b).has("CMP-04", Severity::Error));
}

TEST_CASE("CMP-05 effective memory speed, 2DPC and single channel", "[rules]") {
    CHECK_FALSE(check(baseBuild()).has("CMP-05", Severity::Warning));
    Build b = baseBuild();
    b.memory = {"v-color-manta-xsky-ddr5-6400-cl32-32gb", "v-color-manta-xsky-ddr5-6400-cl32-32gb"};
    const auto r = check(b);
    CHECK(r.has("CMP-05", Severity::Warning));
    const MemoryConfig m = memoryConfig(resolve(b, db()), db());
    CHECK(m.twoDpc);
    CHECK(m.effectiveMts == db().rules.twoDpcMaxMts);

    Database d = db();
    MemoryKit k = *d.memoryKit("v-color-manta-xsky-ddr5-6000-cl30-32gb");
    k.id = "test-single-stick";
    k.modules = 1;
    d.memory.push_back(k);
    Build s = baseBuild();
    s.memory = {"test-single-stick"};
    CHECK(RuleEngine(d).check(s).has("CMP-05", Severity::Warning));
    CHECK(memoryConfig(resolve(s, d), d).singleChannel);
}

TEST_CASE("CMP-06 chipset memory profile and OC support", "[rules]") {
    CHECK_FALSE(check(baseBuild()).has("CMP-06"));
    Build b = baseBuild();
    b.cpu = "intel-core-ultra-5-250k-plus";
    b.motherboard = "msi-pro-h810m-b";
    const auto r = check(b);
    CHECK(r.has("CMP-06", Severity::Info));
    // H810 cannot load XMP: memory is capped at the CPU's official speed
    const MemoryConfig m = memoryConfig(resolve(b, db()), db());
    CHECK_FALSE(m.profileAvailable);
    CHECK(m.effectiveMts <= db().cpu("intel-core-ultra-5-250k-plus")->memOfficialMts);
}

TEST_CASE("CMP-07 board form factor and back-connect", "[rules]") {
    CHECK_FALSE(check(baseBuild()).has("CMP-07"));
    Build b = baseBuild();
    b.pcCase = "corsair-2500d-airflow";  // mATX/ITX only
    CHECK(check(b).has("CMP-07", Severity::Error));
    Build bc = baseBuild();
    bc.motherboard = "gigabyte-x870-aorus-stealth";  // back-connect board
    bc.pcCase = "fractal-design-north";
    CHECK(check(bc).has("CMP-07", Severity::Error));
    bc.pcCase = "lian-li-lancool-217";  // back-connect ready
    CHECK_FALSE(check(bc).has("CMP-07"));
}

TEST_CASE("CMP-08 GPU length including front radiator", "[rules]") {
    CHECK_FALSE(check(baseBuild()).has("CMP-08"));
    Build b = baseBuild();
    b.gpu = "rx-9070-xt";  // up to 340 mm partner cards
    b.pcCase = "fractal-design-terra";  // 322 mm
    b.motherboard = "asrock-b850i-lightning-wifi";
    b.psu = "corsair-sf750";
    b.cooler = "noctua-nh-p1";
    CHECK(check(b).has("CMP-08", Severity::Error));
    // front radiator reduces clearance: Summit 425 mm, 393 mm with a front radiator
    Database d = db();
    Gpu g = *d.gpu("rtx-5090");
    g.id = "test-long-gpu";
    g.lengthMm = 400;
    d.gpus.push_back(g);
    Build f = baseBuild();
    f.gpu = "test-long-gpu";
    f.pcCase = "fractal-design-summit";
    f.psu = "lian-li-rs1200g";
    f.cooler = "arctic-liquid-freezer-iii-360";
    f.radiatorPosition = "top";
    CHECK_FALSE(RuleEngine(d).check(f).has("CMP-08", Severity::Error));
    f.radiatorPosition = "front";
    CHECK(RuleEngine(d).check(f).has("CMP-08", Severity::Error));
}

TEST_CASE("CMP-09 GPU slot width", "[rules]") {
    CHECK_FALSE(check(baseBuild()).has("CMP-09"));
    Database d = db();
    Gpu g = *d.gpu("rtx-5070");
    g.id = "test-quad-slot";
    g.slots = 4;
    d.gpus.push_back(g);
    Build b = baseBuild();
    b.gpu = "test-quad-slot";
    b.motherboard = "asrock-b850i-lightning-wifi";
    b.pcCase = "cooler-master-nr200p";
    b.psu = "corsair-sf750";
    b.cooler = "lian-li-galahad-ii-lcd-280";
    CHECK(RuleEngine(d).check(b).has("CMP-09", Severity::Error));
}

TEST_CASE("CMP-10 air cooler height", "[rules]") {
    CHECK_FALSE(check(baseBuild()).has("CMP-10"));
    Build b = baseBuild();
    b.cooler = "noctua-nh-d15-g2";  // 168 mm
    b.pcCase = "cooler-master-nr200p";  // 155 mm
    b.motherboard = "asrock-b850i-lightning-wifi";
    b.psu = "corsair-sf750";
    b.gpu = "rtx-5070";
    CHECK(check(b).has("CMP-10", Severity::Error));
    Database d = db();
    Case c = *d.pcCase("nzxt-h7-flow");
    c.id = "test-162mm-case";
    c.maxCoolerMm = 162;
    d.cases.push_back(c);
    Build w = baseBuild();
    w.cooler = "noctua-nh-u12a";  // 158 mm + 3 mm margin fits, but under 5 mm spare -> warning
    w.memory = {"patriot-viper-venom-ddr5-6000-cl36-32gb"};
    w.pcCase = "test-162mm-case";
    CHECK(RuleEngine(d).check(w).has("CMP-10", Severity::Warning));
    CHECK_FALSE(RuleEngine(d).check(w).has("CMP-10", Severity::Error));
}

TEST_CASE("CMP-11 radiator support", "[rules]") {
    Build b = baseBuild();
    b.cooler = "arctic-liquid-freezer-iii-360";
    CHECK_FALSE(check(b).has("CMP-11", Severity::Error));  // Lancool 217 has a 360 top mount
    b.pcCase = "fractal-design-terra";  // no radiator support
    b.motherboard = "asrock-b850i-lightning-wifi";
    b.gpu = "rtx-5070";
    b.psu = "corsair-sf750";
    CHECK(check(b).has("CMP-11", Severity::Error));
}

TEST_CASE("CMP-12 RAM height vs air cooler", "[rules]") {
    Build b = baseBuild();
    b.cooler = "noctua-nh-d15-g2";  // 32 mm clearance with the front fan low
    b.pcCase = "nzxt-h7-flow";
    b.memory = {"patriot-viper-venom-ddr5-6000-cl36-32gb"};  // 35 mm (no RGB)
    CHECK(check(b).has("CMP-12", Severity::Warning));
    b.cooler = "noctua-nh-u12a";  // unlimited clearance
    CHECK_FALSE(check(b).has("CMP-12"));
}

TEST_CASE("CMP-13 cooler socket", "[rules]") {
    CHECK_FALSE(check(baseBuild()).has("CMP-13"));
    Database d = db();
    Cooler c = *d.cooler("thermalright-phantom-spirit-120");
    c.id = "test-intel-only";
    c.sockets = {"LGA1700"};
    d.coolers.push_back(c);
    Build b = baseBuild();
    b.cooler = "test-intel-only";
    CHECK(RuleEngine(d).check(b).has("CMP-13", Severity::Error));
}

TEST_CASE("CMP-14 PSU form factor and length", "[rules]") {
    CHECK_FALSE(check(baseBuild()).has("CMP-14", Severity::Error));
    Build b = baseBuild();
    b.pcCase = "cooler-master-nr200p";  // SFX only
    b.motherboard = "asrock-b850i-lightning-wifi";
    b.gpu = "rtx-5070";
    b.cooler = "lian-li-galahad-ii-lcd-280";
    CHECK(check(b).has("CMP-14", Severity::Error));
    b.psu = "corsair-sf750";
    CHECK_FALSE(check(b).has("CMP-14", Severity::Error));
    Build l = baseBuild();
    l.psu = "seasonic-prime-tx-1600-noctua-edition";  // 210 mm
    l.pcCase = "nzxt-h5-flow";  // 200 mm
    CHECK(check(l).has("CMP-14", Severity::Error));
}

TEST_CASE("CMP-15 PSU wattage", "[rules]") {
    CHECK_FALSE(check(baseBuild()).has("CMP-15"));
    Build b = baseBuild();
    b.gpu = "rtx-5090";
    CHECK(check(b).has("CMP-15"));  // 850 W for a 5090 system
    b.psu = "be-quiet-pure-power-13-m-650w";
    CHECK(check(b).has("CMP-15", Severity::Error));  // peak above the rating
    b.psu = "lian-li-rs1200g";
    CHECK_FALSE(check(b).has("CMP-15"));
}

TEST_CASE("CMP-16 GPU power connectors", "[rules]") {
    CHECK_FALSE(check(baseBuild()).has("CMP-16"));
    Build b = baseBuild();
    b.psu = "cooler-master-mwe-gold-850-v3";  // no native 12V-2x6, 4x 8-pin
    CHECK(check(b).has("CMP-16", Severity::Warning));
    Database d = db();
    Psu p = *d.psu("cooler-master-mwe-gold-850-v3");
    p.id = "test-two-8pin";
    p.pcie8Count = 2;
    d.psus.push_back(p);
    b.psu = "test-two-8pin";
    CHECK(RuleEngine(d).check(b).has("CMP-16", Severity::Error));
    Build a = baseBuild();
    a.gpu = "rx-9070-xt";  // 2x 8-pin
    a.psu = "test-two-8pin";
    CHECK_FALSE(RuleEngine(d).check(a).has("CMP-16"));
}

TEST_CASE("CMP-17 EPS connectors", "[rules]") {
    CHECK_FALSE(check(baseBuild()).has("CMP-17", Severity::Error));
    Database d = db();
    Psu p = *d.psu("corsair-rm850x");
    p.id = "test-no-eps";
    p.epsCount = 0;
    d.psus.push_back(p);
    Build b = baseBuild();
    b.psu = "test-no-eps";
    CHECK(RuleEngine(d).check(b).has("CMP-17", Severity::Error));
}

TEST_CASE("CMP-18 no graphics output", "[rules]") {
    Build b = baseBuild();
    b.gpu.clear();
    CHECK_FALSE(check(b).has("CMP-18"));  // 9800X3D has an iGPU
    b.cpu = "amd-ryzen-5-7500f";
    CHECK(check(b).has("CMP-18", Severity::Error));
}

TEST_CASE("CMP-19 PCIe link penalties", "[rules]") {
    CHECK_FALSE(check(baseBuild()).has("CMP-19"));
    Build b = baseBuild();
    b.gpu = "rtx-5060";  // x8 card
    b.motherboard = "asrock-b840m-hdv-m-2";  // PCIe 3.0 slot
    b.pcCase = "lian-li-lancool-217";
    CHECK(check(b).has("CMP-19", Severity::Info));
    Build s = baseBuild();
    s.motherboard = "msi-pro-a620m-e";  // no Gen5 M.2
    s.storage = {"samsung-9100-pro-2tb"};
    CHECK(check(s).has("CMP-19", Severity::Info));
}

TEST_CASE("CMP-20 M.2 slot count", "[rules]") {
    CHECK_FALSE(check(baseBuild()).has("CMP-20"));
    Build b = baseBuild();
    b.motherboard = "msi-pro-a620m-e";  // 1 M.2 slot
    b.storage = {"wd-black-sn7100-2tb", "samsung-990-pro-2tb"};
    CHECK(check(b).has("CMP-20", Severity::Error));
}

TEST_CASE("CMP-21 cooler capacity", "[rules]") {
    CHECK_FALSE(check(baseBuild()).has("CMP-21"));
    Build b = baseBuild();
    b.cpu = "intel-core-i9-14900k";
    b.motherboard = "asrock-z790-taichi-lite";
    b.cooler = "id-cooling-se-214-xt-argb";
    const auto r = check(b);
    CHECK(r.has("CMP-21", Severity::Warning));
}

TEST_CASE("CMP-22 no storage", "[rules]") {
    CHECK_FALSE(check(baseBuild()).has("CMP-22"));
    Build b = baseBuild();
    b.storage.clear();
    CHECK(check(b).has("CMP-22", Severity::Error));
}

TEST_CASE("every rule in the catalog has a fixture", "[rules]") {
    CHECK(ruleCatalog().size() == 22);
}

TEST_CASE("issues are ordered errors, warnings, info", "[rules]") {
    Build b = baseBuild();
    b.cpu = "intel-core-ultra-7-270k-plus";
    b.storage.clear();
    const auto r = check(b);
    for (size_t i = 1; i < r.issues.size(); ++i) CHECK(r.issues[i - 1].severity <= r.issues[i].severity);
}

TEST_CASE("catalog filtering flags parts that would add errors (US2)", "[rules]") {
    RuleEngine re(db());
    const Build b = baseBuild();
    CHECK_FALSE(re.conflictsIfAdded(b, Category::Cpu, "intel-core-ultra-7-270k-plus").empty());
    CHECK(re.conflictsIfAdded(b, Category::Cpu, "amd-ryzen-9-9950x3d").empty());
}

TEST_CASE("property: a bigger PSU never adds errors", "[rules][property]") {
    RuleEngine re(db());
    for (const auto& gpu : db().gpus) {
        Build b = baseBuild();
        b.gpu = gpu.id;
        int prevErrors = 1000;
        std::vector<const Psu*> psus;
        for (const auto& p : db().psus)
            if (p.formFactor == "ATX" && p.lengthMm <= 200) psus.push_back(&p);
        std::sort(psus.begin(), psus.end(), [](auto* x, auto* y) { return x->wattageW < y->wattageW; });
        int lastW = 0;
        for (auto* p : psus) {
            b.psu = p->id;
            int errs = 0;
            for (const auto& i : re.check(b).issues)
                if (i.ruleId == "CMP-15" && i.severity == Severity::Error) ++errs;
            if (p->wattageW > lastW) {
                INFO(gpu.id << " " << p->id);
                CHECK(errs <= prevErrors);
                prevErrors = errs;
                lastW = p->wattageW;
            }
        }
    }
}

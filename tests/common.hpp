#pragma once
#include "ssembl/report.hpp"

namespace ssembl::test {

inline const Database& db() {
    static const Database d = Database::load(SSEMBL_TEST_DATA_DIR);
    return d;
}

/// A complete, error-free reference build used as the base for rule fixtures.
inline Build baseBuild() {
    Build b;
    b.name = "Base";
    b.cpu = "amd-ryzen-7-9800x3d";
    b.gpu = "rtx-5070-ti";
    b.motherboard = "msi-mag-b850-tomahawk-wifi-ii";
    b.cooler = "thermalright-phantom-spirit-120";
    b.memory = {"teamgroup-t-force-vulcan-eco-ddr5-6400-32gb"};
    b.storage = {"wd-black-sn7100-2tb"};
    b.psu = "corsair-rm850x";
    b.pcCase = "lian-li-lancool-217";
    return b;
}

}  // namespace ssembl::test

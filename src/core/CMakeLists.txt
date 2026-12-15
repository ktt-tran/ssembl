add_library(ssembl_core
    database.cpp
    build.cpp
    sim.cpp
    compat.cpp
    advisor.cpp
    report.cpp
    catalog.cpp
    optimizer.cpp
    prices.cpp
)
add_library(ssembl::core ALIAS ssembl_core)
target_include_directories(ssembl_core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_link_libraries(ssembl_core PUBLIC nlohmann_json::nlohmann_json PRIVATE ssembl_warnings)
target_compile_definitions(ssembl_core PRIVATE SSEMBL_DEFAULT_DATA_DIR="${SSEMBL_DATA_DIR}")
target_compile_definitions(ssembl_core PUBLIC SSEMBL_VERSION="${PROJECT_VERSION}")
target_compile_features(ssembl_core PUBLIC cxx_std_20)

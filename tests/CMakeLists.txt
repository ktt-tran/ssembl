add_executable(ssembl_tests
    unit/test_database.cpp
    unit/test_sim.cpp
    unit/test_advisor_report.cpp
    unit/test_catalog.cpp
    unit/test_optimizer.cpp
    unit/test_prices.cpp
    rules/test_rules.cpp
    golden/test_golden.cpp
)
target_link_libraries(ssembl_tests PRIVATE ssembl::core Catch2::Catch2WithMain nlohmann_json::nlohmann_json ssembl_warnings)
target_compile_definitions(ssembl_tests PRIVATE
    SSEMBL_TEST_DATA_DIR="${PROJECT_SOURCE_DIR}/data"
    SSEMBL_TEST_GOLDEN="${CMAKE_CURRENT_SOURCE_DIR}/golden/golden_builds.json")
include(CTest)
include(Catch)
catch_discover_tests(ssembl_tests)

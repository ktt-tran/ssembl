add_executable(ssembl-cli main.cpp)
target_link_libraries(ssembl-cli PRIVATE ssembl::core CLI11::CLI11 ssembl_warnings)
# ship the data folder next to the binary so it runs from the build tree
add_custom_command(TARGET ssembl-cli POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_directory ${PROJECT_SOURCE_DIR}/data $<TARGET_FILE_DIR:ssembl-cli>/data)
install(TARGETS ssembl-cli RUNTIME DESTINATION bin)
install(DIRECTORY ${PROJECT_SOURCE_DIR}/data/ DESTINATION share/ssembl/data)

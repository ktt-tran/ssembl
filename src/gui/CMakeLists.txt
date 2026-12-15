add_executable(ssembl-gui WIN32 main.cpp app.cpp)
target_link_libraries(ssembl-gui PRIVATE ssembl::core imgui_lib ssembl_warnings)
if(WIN32)
    # WIN32 subsystem: keep a normal main() entry point
    if(MSVC)
        target_link_options(ssembl-gui PRIVATE /ENTRY:mainCRTStartup)
    else()
        target_link_options(ssembl-gui PRIVATE -mconsole)
    endif()
endif()
add_custom_command(TARGET ssembl-gui POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_directory ${PROJECT_SOURCE_DIR}/data $<TARGET_FILE_DIR:ssembl-gui>/data)
install(TARGETS ssembl-gui RUNTIME DESTINATION bin)

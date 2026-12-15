set(GUI_SOURCES main.cpp app.cpp)
if(WIN32)
    list(APPEND GUI_SOURCES ${PROJECT_SOURCE_DIR}/packaging/ssembl.rc)
endif()
if(APPLE)
    set(ICNS ${PROJECT_SOURCE_DIR}/packaging/ssembl.icns)
    set_source_files_properties(${ICNS} PROPERTIES MACOSX_PACKAGE_LOCATION Resources)
    list(APPEND GUI_SOURCES ${ICNS})
endif()
add_executable(ssembl-gui WIN32 MACOSX_BUNDLE ${GUI_SOURCES})
target_link_libraries(ssembl-gui PRIVATE ssembl::core imgui_lib ssembl_warnings)
set_target_properties(ssembl-gui PROPERTIES
    OUTPUT_NAME $<IF:$<BOOL:${APPLE}>,ssembl,ssembl-gui>
    MACOSX_BUNDLE_BUNDLE_NAME "ssembl"
    MACOSX_BUNDLE_GUI_IDENTIFIER "io.github.ktt-tran.ssembl"
    MACOSX_BUNDLE_ICON_FILE "ssembl.icns"
    MACOSX_BUNDLE_SHORT_VERSION_STRING "${PROJECT_VERSION}"
    MACOSX_BUNDLE_BUNDLE_VERSION "${PROJECT_VERSION}"
    MACOSX_BUNDLE_COPYRIGHT "MIT License")
if(WIN32)
    # WIN32 subsystem: keep a normal main() entry point
    if(MSVC)
        target_link_options(ssembl-gui PRIVATE /ENTRY:mainCRTStartup)
    else()
        target_link_options(ssembl-gui PRIVATE -mconsole)
    endif()
endif()
if(APPLE)
    # data lives inside the bundle: ssembl.app/Contents/Resources/data
    add_custom_command(TARGET ssembl-gui POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_directory ${PROJECT_SOURCE_DIR}/data
                $<TARGET_BUNDLE_CONTENT_DIR:ssembl-gui>/Resources/data)
else()
    add_custom_command(TARGET ssembl-gui POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_directory ${PROJECT_SOURCE_DIR}/data $<TARGET_FILE_DIR:ssembl-gui>/data)
endif()
install(TARGETS ssembl-gui RUNTIME DESTINATION ${SSEMBL_INSTALL_BIN} BUNDLE DESTINATION .)

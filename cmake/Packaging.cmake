# CPack: Windows .zip, macOS .dmg, Linux .tar.gz (the AppImage is made in CI from the same install tree).
install(DIRECTORY ${PROJECT_SOURCE_DIR}/data/ DESTINATION ${SSEMBL_INSTALL_DATA}
        PATTERN "verified" EXCLUDE)
install(FILES ${PROJECT_SOURCE_DIR}/LICENSE ${PROJECT_SOURCE_DIR}/README.md ${PROJECT_SOURCE_DIR}/CHANGELOG.md
              ${PROJECT_SOURCE_DIR}/docs/user-guide.md
        DESTINATION ${SSEMBL_INSTALL_DOC})
if(UNIX AND NOT APPLE)
    install(FILES ${PROJECT_SOURCE_DIR}/packaging/ssembl.desktop DESTINATION ${CMAKE_INSTALL_DATADIR}/applications)
    install(FILES ${PROJECT_SOURCE_DIR}/packaging/ssembl.png
            DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/512x512/apps)
endif()

if(WIN32)
    # ship the MSVC runtime DLLs in the zip so no redistributable install is needed
    set(CMAKE_INSTALL_SYSTEM_RUNTIME_DESTINATION ".")
    include(InstallRequiredSystemLibraries)
endif()

set(CPACK_PACKAGE_NAME "ssembl")
set(CPACK_PACKAGE_VENDOR "ssembl")
set(CPACK_PACKAGE_DESCRIPTION_SUMMARY "${PROJECT_DESCRIPTION}")
set(CPACK_PACKAGE_VERSION "${PROJECT_VERSION}")
set(CPACK_PACKAGE_HOMEPAGE_URL "https://github.com/ktt-tran/ssembl")
set(CPACK_RESOURCE_FILE_LICENSE "${PROJECT_SOURCE_DIR}/LICENSE")
set(CPACK_PACKAGE_INSTALL_DIRECTORY "ssembl")
set(CPACK_STRIP_FILES ON)
if(WIN32)
    set(CPACK_GENERATOR "ZIP")
    set(CPACK_SYSTEM_NAME "windows-x64")
elseif(APPLE)
    set(CPACK_GENERATOR "DragNDrop")
    set(CPACK_SYSTEM_NAME "macos-${CMAKE_SYSTEM_PROCESSOR}")
    set(CPACK_DMG_VOLUME_NAME "ssembl ${PROJECT_VERSION}")
else()
    set(CPACK_GENERATOR "TGZ")
    set(CPACK_SYSTEM_NAME "linux-x86_64")
endif()
set(CPACK_PACKAGE_FILE_NAME "ssembl-${PROJECT_VERSION}-${CPACK_SYSTEM_NAME}")
include(CPack)

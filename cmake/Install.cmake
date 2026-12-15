# Install layout shared by the CLI and the GUI.
#   Linux:   bin/ssembl-cli, bin/ssembl-gui, share/ssembl/data, desktop file and icon
#   Windows: ssembl-cli.exe, ssembl-gui.exe and data/ side by side (zip)
#   macOS:   ssembl.app (data inside Contents/Resources), ssembl-cli and data/ next to it (dmg)
# Database::findDataDir looks in exactly these places.
include(GNUInstallDirs)
if(WIN32 OR APPLE)
    set(SSEMBL_INSTALL_BIN ".")
    set(SSEMBL_INSTALL_DATA "data")
    set(SSEMBL_INSTALL_DOC ".")
else()
    set(SSEMBL_INSTALL_BIN "${CMAKE_INSTALL_BINDIR}")
    set(SSEMBL_INSTALL_DATA "${CMAKE_INSTALL_DATADIR}/ssembl/data")
    set(SSEMBL_INSTALL_DOC "${CMAKE_INSTALL_DOCDIR}")
endif()

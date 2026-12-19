# Cross-platform (macOS / Linux) build of MPC-HC: Qt 6 user interface on top
# of an FFmpeg playback engine. The Windows version is built with the Visual
# Studio solution in the repository root and is not affected by this file.

cmake_minimum_required(VERSION 3.19)

# Keep the version in sync with include/version.h
file(STRINGS "${CMAKE_CURRENT_SOURCE_DIR}/../../include/version.h" MPC_VERSION_LINES
     REGEX "^#define MPC_VERSION_(MAJOR|MINOR|PATCH) ")
foreach(part MAJOR MINOR PATCH)
    string(REGEX MATCH "MPC_VERSION_${part} +([0-9]+)" _ "${MPC_VERSION_LINES}")
    set(MPC_VERSION_${part} "${CMAKE_MATCH_1}")
endforeach()

project(mpc-hc
    VERSION ${MPC_VERSION_MAJOR}.${MPC_VERSION_MINOR}.${MPC_VERSION_PATCH}
    DESCRIPTION "Media Player Classic - Home Cinema"
    LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()

find_package(Qt6 6.4 REQUIRED COMPONENTS Core Gui Widgets OpenGL OpenGLWidgets Multimedia Network Svg)
find_package(Qt6 6.4 QUIET COMPONENTS DBus)

find_package(PkgConfig REQUIRED)
# FFmpeg 6.1 or newer
pkg_check_modules(FFMPEG REQUIRED IMPORTED_TARGET
    libavdevice>=60.3
    libavformat>=60.16
    libavcodec>=60.31
    libavutil>=58.29
    libavfilter>=9.12
    libswscale>=7.5)
pkg_check_modules(LIBASS REQUIRED IMPORTED_TARGET libass>=0.14)

# Everything except main() is a library, so that the tests can link it too.
set(MPC_CORE_SOURCES
    core/AudioOutput.cpp
    core/AudioOutput.h
    core/Clock.h
    core/MediaUtils.cpp
    core/MediaUtils.h
    core/PlayerCore.cpp
    core/PlayerCore.h
    core/Queues.h
    core/Subtitles.cpp
    core/Subtitles.h
    platform/AppleFrameProcessor.h
    platform/PowerActions.cpp
    platform/PowerActions.h
    platform/SleepInhibitor.cpp
    platform/SleepInhibitor.h
    ui/DeviceDialog.cpp
    ui/DeviceDialog.h
    ui/EdlWidget.cpp
    ui/EdlWidget.h
    ui/MainWindow.cpp
    ui/MainWindow.h
    ui/OptionsDialog.cpp
    ui/OptionsDialog.h
    ui/PlaylistWidget.cpp
    ui/PlaylistWidget.h
    ui/PoTranslator.cpp
    ui/PoTranslator.h
    ui/SeekBar.cpp
    ui/SeekBar.h
    ui/Settings.h
    ui/ShaderDialog.cpp
    ui/ShaderDialog.h
    ui/SubresyncWidget.cpp
    ui/SubresyncWidget.h
    ui/SubtitleDownloadDialog.cpp
    ui/SubtitleDownloadDialog.h
    ui/VideoWidget.cpp
    ui/VideoWidget.h
    ui/WebServer.cpp
    ui/WebServer.h)

qt_add_library(mpc-hc-core STATIC ${MPC_CORE_SOURCES})
# Neural video processing of macOS (VideoToolbox); a stub everywhere else.
if(APPLE)
    enable_language(OBJCXX)
    target_sources(mpc-hc-core PRIVATE platform/AppleFrameProcessor.mm)
    set_source_files_properties(platform/AppleFrameProcessor.mm PROPERTIES
        COMPILE_FLAGS "-fobjc-arc" SKIP_AUTOMOC ON)
    target_link_libraries(mpc-hc-core PUBLIC
        "-framework VideoToolbox" "-framework CoreVideo" "-framework CoreMedia" "-framework Foundation")
else()
    target_sources(mpc-hc-core PRIVATE platform/AppleFrameProcessor_stub.cpp)
endif()
target_include_directories(mpc-hc-core PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_compile_definitions(mpc-hc-core PUBLIC
    MPC_VERSION_STRING="${PROJECT_VERSION}"
    __STDC_CONSTANT_MACROS)
target_link_libraries(mpc-hc-core PUBLIC
    Qt6::Core Qt6::Gui Qt6::Widgets Qt6::OpenGL Qt6::OpenGLWidgets Qt6::Multimedia Qt6::Network Qt6::Svg
    PkgConfig::FFMPEG PkgConfig::LIBASS)
if(APPLE)
    target_link_libraries(mpc-hc-core PUBLIC "-framework IOKit" "-framework CoreFoundation")
    # OpenGL is deprecated on macOS but still the common denominator with Linux.
    target_compile_definitions(mpc-hc-core PUBLIC GL_SILENCE_DEPRECATION)
endif()
if(TARGET Qt6::DBus AND UNIX AND NOT APPLE)
    target_link_libraries(mpc-hc-core PUBLIC Qt6::DBus)
    target_compile_definitions(mpc-hc-core PUBLIC MPC_HAVE_DBUS)
endif()
if(CMAKE_CXX_COMPILER_ID MATCHES "Clang|GNU")
    target_compile_options(mpc-hc-core PRIVATE -Wall -Wextra)
endif()

# The translations of the Windows version are reused as they are: the gettext
# catalogs are embedded and read at run time (see ui/PoTranslator). The
# strings that only exist in this version are translated in translations/.
set(MPC_PO_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../mpc-hc/mpcresources/PO")
file(GLOB MPC_PO_FILES CONFIGURE_DEPENDS
    "${MPC_PO_DIR}/mpc-hc.*.menus.po"
    "${MPC_PO_DIR}/mpc-hc.*.dialogs.po"
    "${MPC_PO_DIR}/mpc-hc.*.strings.po")
file(GLOB MPC_QT_PO_FILES CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/translations/*.po")

# Embeds the artwork, the shaders and the translations into an executable.
function(mpc_add_resources target)
    target_sources(${target} PRIVATE "${PROJECT_SOURCE_DIR}/resources.qrc")
    qt_add_resources(${target} "translations" PREFIX "/po" BASE "${MPC_PO_DIR}" FILES ${MPC_PO_FILES})
    qt_add_resources(${target} "translations_qt" PREFIX "/po-qt" BASE "${PROJECT_SOURCE_DIR}/translations"
        FILES ${MPC_QT_PO_FILES})
endfunction()

if(APPLE)
    set(MPC_ICON "${CMAKE_CURRENT_SOURCE_DIR}/packaging/mpc-hc.icns")
    set_source_files_properties("${MPC_ICON}" PROPERTIES MACOSX_PACKAGE_LOCATION Resources)
    qt_add_executable(mpc-hc MACOSX_BUNDLE main.cpp "${MPC_ICON}")
    set_target_properties(mpc-hc PROPERTIES
        OUTPUT_NAME "MPC-HC"
        MACOSX_BUNDLE_INFO_PLIST "${CMAKE_CURRENT_SOURCE_DIR}/packaging/Info.plist.in"
        MACOSX_BUNDLE_BUNDLE_NAME "MPC-HC"
        MACOSX_BUNDLE_GUI_IDENTIFIER "org.mpc-hc.mpc-hc"
        MACOSX_BUNDLE_BUNDLE_VERSION "${PROJECT_VERSION}"
        MACOSX_BUNDLE_SHORT_VERSION_STRING "${PROJECT_VERSION}"
        MACOSX_BUNDLE_ICON_FILE "mpc-hc.icns")
else()
    qt_add_executable(mpc-hc main.cpp)
endif()
target_link_libraries(mpc-hc PRIVATE mpc-hc-core)
mpc_add_resources(mpc-hc)
if(CMAKE_CXX_COMPILER_ID MATCHES "Clang|GNU")
    target_compile_options(mpc-hc PRIVATE -Wall -Wextra)
endif()

# Tests: "ctest --test-dir <build directory>"
option(MPC_BUILD_TESTS "Build the unit tests" ON)
if(MPC_BUILD_TESTS)
    find_package(Qt6 6.4 QUIET COMPONENTS Test)
    if(TARGET Qt6::Test)
        enable_testing()
        qt_add_executable(mpc-hc-tests tests/tst_player.cpp)
        target_link_libraries(mpc-hc-tests PRIVATE mpc-hc-core Qt6::Test)
        mpc_add_resources(mpc-hc-tests)
        add_test(NAME mpc-hc-tests COMMAND mpc-hc-tests)
    else()
        message(STATUS "Qt Test not found: the unit tests are not built")
    endif()
endif()

include(GNUInstallDirs)
if(APPLE)
    install(TARGETS mpc-hc BUNDLE DESTINATION .)
else()
    install(TARGETS mpc-hc RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
    install(FILES packaging/mpc-hc.desktop DESTINATION ${CMAKE_INSTALL_DATADIR}/applications)
    install(FILES res/mpc-hc.png DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/256x256/apps)
endif()

# Packages: "cpack -G DEB" (or RPM, TGZ) in the build directory on Linux.
# On macOS use packaging/make-macos-app.sh instead.
if(UNIX AND NOT APPLE)
    install(FILES packaging/org.mpc_hc.mpc-hc.metainfo.xml DESTINATION ${CMAKE_INSTALL_DATADIR}/metainfo)
    set(CPACK_PACKAGE_NAME "mpc-hc")
    set(CPACK_PACKAGE_VERSION "${PROJECT_VERSION}")
    set(CPACK_PACKAGE_VENDOR "MPC-HC Team")
    set(CPACK_PACKAGE_CONTACT "MPC-HC Team <https://mpc-hc.org/>")
    set(CPACK_PACKAGE_DESCRIPTION_SUMMARY "Media Player Classic - Home Cinema")
    set(CPACK_PACKAGE_DESCRIPTION "Lightweight media player built on Qt and FFmpeg: hardware decoding, subtitles (libass), pixel shaders, playlists and a web interface.")
    set(CPACK_PACKAGE_HOMEPAGE_URL "https://mpc-hc.org/")
    set(CPACK_RESOURCE_FILE_LICENSE "${CMAKE_CURRENT_SOURCE_DIR}/../../COPYING.txt")
    set(CPACK_STRIP_FILES ON)
    set(CPACK_GENERATOR "DEB" CACHE STRING "Package formats")
    set(CPACK_DEBIAN_PACKAGE_SECTION "video")
    set(CPACK_DEBIAN_PACKAGE_SHLIBDEPS ON)
    set(CPACK_DEBIAN_FILE_NAME DEB-DEFAULT)
    set(CPACK_RPM_PACKAGE_LICENSE "GPL-3.0-or-later")
    set(CPACK_RPM_PACKAGE_GROUP "Applications/Multimedia")
    set(CPACK_RPM_FILE_NAME RPM-DEFAULT)
    include(CPack)
endif()

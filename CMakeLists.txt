cmake_minimum_required(VERSION 3.22)
project(KobaltInstaller VERSION 1.0.0 LANGUAGES C CXX)

find_package(Qt6 6.11 REQUIRED COMPONENTS Widgets Network)
qt_standard_project_setup()
include(CTest)

set(miniz_archive "https://github.com/richgel999/miniz/releases/download/3.1.2/miniz-3.1.2.zip"
    CACHE STRING "Path or URL of the pinned miniz source archive")
set(miniz_sha f0446d863f9c19926ad9483c523fdc42e42b8d4a6a431d27e09d49c79a140d9a)
include(FetchContent)
if(POLICY CMP0135)
    cmake_policy(SET CMP0135 NEW)
endif()
FetchContent_Declare(installer_miniz URL "${miniz_archive}" URL_HASH "SHA256=${miniz_sha}")
FetchContent_MakeAvailable(installer_miniz)
add_library(installer_miniz STATIC "${installer_miniz_SOURCE_DIR}/miniz.c")
target_include_directories(installer_miniz SYSTEM PUBLIC "${installer_miniz_SOURCE_DIR}")

add_library(installer_core STATIC installer.cpp installer.h)
target_compile_features(installer_core PUBLIC cxx_std_17)
target_link_libraries(installer_core PUBLIC Qt6::Network PRIVATE installer_miniz)

qt_add_executable(kobalt-installer WIN32 MACOSX_BUNDLE main.cpp)
target_link_libraries(kobalt-installer PRIVATE installer_core Qt6::Widgets)
qt_add_resources(kobalt-installer installer_fonts PREFIX "/" FILES
    assets/fonts/IBMPlexSans-Regular.ttf
    assets/fonts/IBMPlexMono-Regular.ttf
    assets/fonts/InstrumentSerif-Regular.ttf
    assets/fonts/InstrumentSerif-Italic.ttf)
if(MSVC)
    target_compile_options(installer_core PRIVATE /utf-8)
    target_compile_options(kobalt-installer PRIVATE /utf-8)
endif()
set_target_properties(kobalt-installer PROPERTIES
    OUTPUT_NAME "Kobalt Installer"
    MACOSX_BUNDLE_BUNDLE_NAME "Kobalt Installer"
    MACOSX_BUNDLE_GUI_IDENTIFIER "be.nicoverbruggen.kobalt.installer")
if(UNIX AND NOT APPLE)
    set_target_properties(kobalt-installer PROPERTIES OUTPUT_NAME kobalt-installer)
    set_target_properties(kobalt-installer PROPERTIES INSTALL_RPATH "$ORIGIN/../${CMAKE_INSTALL_LIBDIR}")
    set(KOBALT_APPIMAGETOOL "" CACHE FILEPATH "Path to the native appimagetool executable")
    set(KOBALT_APPIMAGE_RUNTIME "" CACHE FILEPATH "Path to the AppImage type-2 runtime")
    add_custom_target(appimage
        COMMAND "${CMAKE_COMMAND}"
            "-DBUILD_DIR=${CMAKE_CURRENT_BINARY_DIR}"
            "-DARCH=${CMAKE_SYSTEM_PROCESSOR}"
            "-DAPPIMAGETOOL=${KOBALT_APPIMAGETOOL}"
            "-DRUNTIME=${KOBALT_APPIMAGE_RUNTIME}"
            "-DLIBDIR=${CMAKE_INSTALL_LIBDIR}"
            -P "${CMAKE_CURRENT_SOURCE_DIR}/appimage.cmake"
        DEPENDS kobalt-installer VERBATIM)
    install(FILES be.nicoverbruggen.kobalt.installer.desktop DESTINATION share/applications)
    install(FILES "${CMAKE_CURRENT_SOURCE_DIR}/assets/kobalt.svg" DESTINATION share/icons/hicolor/scalable/apps
        RENAME be.nicoverbruggen.kobalt.installer.svg)
endif()
if(APPLE)
    set(license_directory "Kobalt Installer.app/Contents/Resources/licenses")
else()
    set(license_directory share/kobalt-installer/licenses)
endif()
install(TARGETS kobalt-installer BUNDLE DESTINATION . RUNTIME DESTINATION bin)
install(FILES "${CMAKE_CURRENT_SOURCE_DIR}/LICENSE" DESTINATION "${license_directory}" RENAME Kobalt.txt)
install(FILES assets/fonts/IBM-Plex-OFL assets/fonts/Instrument-Serif-OFL
    DESTINATION "${license_directory}")
install(FILES "${installer_miniz_SOURCE_DIR}/LICENSE" DESTINATION "${license_directory}" RENAME miniz.txt)
if(MSVC)
    set(CMAKE_INSTALL_SYSTEM_RUNTIME_DESTINATION bin)
    include(InstallRequiredSystemLibraries)
    set(deploy_options NO_COMPILER_RUNTIME)
elseif(UNIX AND NOT APPLE)
    set(deploy_options INCLUDE_PLUGINS qwayland qoffscreen)
endif()
qt_generate_deploy_app_script(TARGET kobalt-installer OUTPUT_SCRIPT deploy_script
    ${deploy_options} NO_UNSUPPORTED_PLATFORM_ERROR)
install(SCRIPT "${deploy_script}")

if(BUILD_TESTING)
    add_executable(installer-tests tests.cpp)
    target_link_libraries(installer-tests PRIVATE installer_core installer_miniz)
    add_test(NAME installer.packages-and-devices COMMAND installer-tests)
    set(test_tmp "${CMAKE_CURRENT_BINARY_DIR}/test-tmp")
    file(MAKE_DIRECTORY "${test_tmp}")
    set_tests_properties(installer.packages-and-devices PROPERTIES
        ENVIRONMENT "TMPDIR=${test_tmp};TEMP=${test_tmp};TMP=${test_tmp}" TIMEOUT 30)
    add_executable(installer-window-tests window_tests.cpp)
    target_link_libraries(installer-window-tests PRIVATE installer_core Qt6::Widgets)
    if(MSVC)
        target_compile_options(installer-window-tests PRIVATE /utf-8)
    endif()
    add_test(NAME installer.window-drive-swap COMMAND installer-window-tests)
    set_tests_properties(installer.window-drive-swap PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen;TMPDIR=${test_tmp};TEMP=${test_tmp};TMP=${test_tmp}" TIMEOUT 15)
    add_test(NAME installer.window COMMAND kobalt-installer --smoke-test)
    set_tests_properties(installer.window PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 15)
endif()

if(WIN32)
    find_program(KOBALT_MAKENSIS NAMES makensis HINTS "C:/Program Files (x86)/NSIS")
    add_custom_target(windows-exe
        COMMAND "${CMAKE_COMMAND}"
            "-DBUILD_DIR=${CMAKE_CURRENT_BINARY_DIR}"
            "-DMAKENSIS=${KOBALT_MAKENSIS}"
            -P "${CMAKE_CURRENT_SOURCE_DIR}/windows.cmake"
        DEPENDS kobalt-installer VERBATIM)
endif()

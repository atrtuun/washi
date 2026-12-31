cmake_minimum_required(VERSION 3.22)
project(washi VERSION 1.0.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)

include(GNUInstallDirs)
include(CTest)

option(WASHI_BUILD_DEV_TOOLS "Build uninstalled local dev launcher and benchmark binaries" ON)
option(WASHI_INSTALL_DESKTOP_FILES "Install native desktop entry, AppStream metainfo, and hicolor icon" ON)
set(WASHI_LICENSE_INSTALL_DIR "" CACHE STRING
    "Optional install subdirectory under CMAKE_INSTALL_DATADIR for LICENSE and LICENSE-MIT")

find_package(Qt6 6.4 REQUIRED COMPONENTS Core Gui Widgets Svg DBus)
if(BUILD_TESTING)
    find_package(Qt6 6.4 REQUIRED COMPONENTS Test)
endif()
find_package(SQLite3 REQUIRED)
find_package(PkgConfig REQUIRED)
pkg_check_modules(XCB REQUIRED IMPORTED_TARGET xcb)
pkg_check_modules(XCB_SHAPE REQUIRED IMPORTED_TARGET xcb-shape)

configure_file(
    "${CMAKE_CURRENT_SOURCE_DIR}/src/version.h.in"
    "${CMAKE_CURRENT_BINARY_DIR}/generated/version.h"
    @ONLY
)
file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/generated/hicolor-index.theme"
"[Icon Theme]
Name=Hicolor
Comment=Fallback icon theme
Hidden=true
Directories=scalable/apps

[scalable/apps]
Size=24
MinSize=16
MaxSize=512
Context=Applications
Type=Scalable
")

add_library(washi_resources_obj OBJECT
    resources/washi.qrc
)
target_link_libraries(washi_resources_obj PUBLIC Qt6::Core)

add_library(washi_resources INTERFACE)
target_sources(washi_resources INTERFACE $<TARGET_OBJECTS:washi_resources_obj>)
target_link_libraries(washi_resources INTERFACE Qt6::Core)

add_library(washi_preqt STATIC
    src/single_instance.h
    src/single_instance.cpp
    src/xcb_client.h
    src/xcb_client.cpp
    src/xcursor.h
    src/xcursor.cpp
)
target_include_directories(washi_preqt PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
)
target_link_libraries(washi_preqt PUBLIC
    PkgConfig::XCB
    PkgConfig::XCB_SHAPE
    ${CMAKE_DL_LIBS}
)
target_compile_options(washi_preqt PRIVATE
    -Wall -Wextra -Wpedantic
    $<$<CONFIG:Release>:-ffunction-sections;-fdata-sections>
)

add_library(washi_core STATIC
    src/qt_compat.h
    src/config.h
    src/config.cpp
    src/app_identity.h
    src/app_identity.cpp
    src/storage.h
    src/storage.cpp
    src/autostart.h
    src/autostart.cpp
    src/xwm.h
    src/xwm.cpp
    src/motion.h
    src/motion.cpp
    src/whats_new.h
    src/whats_new.cpp
)
target_include_directories(washi_core PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
    "${CMAKE_CURRENT_BINARY_DIR}/generated"
)
target_link_libraries(washi_core PUBLIC
    washi_preqt
    Qt6::Core
    Qt6::Gui
    Qt6::Widgets
    Qt6::DBus
    SQLite::SQLite3
)
target_compile_options(washi_core PRIVATE
    -Wall -Wextra -Wpedantic
    $<$<CONFIG:Release>:-ffunction-sections;-fdata-sections>
)

add_library(washi_ui STATIC
    src/theme.h
    src/theme.cpp
    src/utils.h
    src/utils.cpp
    src/shadow.h
    src/shadow.cpp
    src/focus_ring.h
    src/focus_ring.cpp
    src/widgets.h
    src/widgets.cpp
    src/instance_server.h
    src/instance_server.cpp
    src/sni_suppressor.h
    src/sni_suppressor.cpp
    src/decorator_manager.h
    src/decorator_manager.cpp
    src/note_decorator.h
    src/note_decorator.cpp
    src/file_picker.h
    src/file_picker.cpp
    src/richtext.h
    src/richtext.cpp
    src/text_edit.h
    src/text_edit.cpp
)
target_include_directories(washi_ui PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
)
target_link_libraries(washi_ui PUBLIC
    washi_resources
    washi_core
    Qt6::Widgets
    Qt6::Svg
    Qt6::DBus
)
target_compile_options(washi_ui PRIVATE
    -Wall -Wextra -Wpedantic
    $<$<CONFIG:Release>:-ffunction-sections;-fdata-sections>
)

add_library(washi_note_ui STATIC
    src/collapsed_circle.h
    src/collapsed_circle.cpp
    src/note_widgets.h
    src/note_widgets.cpp
    src/note_window.h
    src/note_window.cpp
)
target_include_directories(washi_note_ui PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
)
target_link_libraries(washi_note_ui PUBLIC
    washi_ui
)
target_compile_options(washi_note_ui PRIVATE
    -Wall -Wextra -Wpedantic
    $<$<CONFIG:Release>:-ffunction-sections;-fdata-sections>
)

add_library(washi_app_ui STATIC
    src/decorator_picker.h
    src/decorator_picker.cpp
    src/notes_list.h
    src/notes_list.cpp
    src/dialogs.h
    src/dialogs.cpp
    src/tray_manager.h
    src/tray_manager.cpp
    src/app_runner.h
    src/app_runner.cpp
)
target_include_directories(washi_app_ui PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
)
target_link_libraries(washi_app_ui PUBLIC
    washi_note_ui
)
target_compile_options(washi_app_ui PRIVATE
    -Wall -Wextra -Wpedantic
    $<$<CONFIG:Release>:-ffunction-sections;-fdata-sections>
)

add_executable(washi
    src/main.cpp
)
target_link_libraries(washi PRIVATE
    washi_app_ui
    Qt6::Widgets
)
target_compile_options(washi PRIVATE
    -Wall -Wextra -Wpedantic
    $<$<CONFIG:Release>:-ffunction-sections;-fdata-sections>
)
target_link_options(washi PRIVATE
    $<$<CONFIG:Release>:-Wl,--gc-sections>
)

if(WASHI_BUILD_DEV_TOOLS)
    add_executable(washi_bench_10notes
        tools/bench_10notes.cpp
    )
    target_link_libraries(washi_bench_10notes PRIVATE
        washi_note_ui
        Qt6::Widgets
    )
    target_compile_options(washi_bench_10notes PRIVATE
        -Wall -Wextra -Wpedantic
        $<$<CONFIG:Release>:-ffunction-sections;-fdata-sections>
    )
    target_link_options(washi_bench_10notes PRIVATE
        $<$<CONFIG:Release>:-Wl,--gc-sections>
    )

    add_executable(washi-dev
        dev/washi_dev_main.cpp
    )
    target_include_directories(washi-dev PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/src"
        "${CMAKE_CURRENT_BINARY_DIR}/generated"
    )
    target_link_libraries(washi-dev PRIVATE
        washi_app_ui
        Qt6::Widgets
    )
    target_compile_options(washi-dev PRIVATE
        -Wall -Wextra -Wpedantic
        $<$<CONFIG:Release>:-ffunction-sections;-fdata-sections>
    )
    target_link_options(washi-dev PRIVATE
        $<$<CONFIG:Release>:-Wl,--gc-sections>
    )
endif()

install(
    TARGETS washi
    RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}"
)
install(
    FILES
        "${CMAKE_CURRENT_SOURCE_DIR}/assets/tray_icon.png"
        "${CMAKE_CURRENT_SOURCE_DIR}/assets/io.github.atrtuun.washi-symbolic.svg"
    DESTINATION "${CMAKE_INSTALL_DATADIR}/washi/assets"
)
install(
    FILES "${CMAKE_CURRENT_BINARY_DIR}/generated/hicolor-index.theme"
    DESTINATION "${CMAKE_INSTALL_DATADIR}/washi/assets/hicolor"
    RENAME "index.theme"
)
install(
    FILES "${CMAKE_CURRENT_SOURCE_DIR}/assets/io.github.atrtuun.washi-symbolic.svg"
    DESTINATION "${CMAKE_INSTALL_DATADIR}/washi/assets/hicolor/scalable/apps"
)
if(WASHI_INSTALL_DESKTOP_FILES)
    install(
        FILES "${CMAKE_CURRENT_SOURCE_DIR}/packaging/io.github.atrtuun.washi.desktop"
        DESTINATION "${CMAKE_INSTALL_DATADIR}/applications"
    )
    install(
        FILES "${CMAKE_CURRENT_SOURCE_DIR}/io.github.atrtuun.washi.metainfo.xml"
        DESTINATION "${CMAKE_INSTALL_DATADIR}/metainfo"
    )
    install(
        FILES "${CMAKE_CURRENT_SOURCE_DIR}/assets/app_icon.png"
        DESTINATION "${CMAKE_INSTALL_DATADIR}/icons/hicolor/512x512/apps"
        RENAME "io.github.atrtuun.washi.png"
    )
    install(
        FILES "${CMAKE_CURRENT_SOURCE_DIR}/assets/io.github.atrtuun.washi-symbolic.svg"
        DESTINATION "${CMAKE_INSTALL_DATADIR}/icons/hicolor/scalable/apps"
    )
endif()
if(WASHI_LICENSE_INSTALL_DIR)
    install(
        FILES
            "${CMAKE_CURRENT_SOURCE_DIR}/LICENSE"
            "${CMAKE_CURRENT_SOURCE_DIR}/LICENSE-MIT"
        DESTINATION "${CMAKE_INSTALL_DATADIR}/${WASHI_LICENSE_INSTALL_DIR}"
    )
endif()

if(BUILD_TESTING)
    function(washi_add_test target_name source_file)
        add_executable(${target_name} ${source_file})
        target_link_libraries(${target_name} PRIVATE
            washi_ui
            Qt6::Widgets
            Qt6::Test
        )
        target_compile_options(${target_name} PRIVATE -Wall -Wextra -Wpedantic)
        add_test(NAME ${target_name} COMMAND ${target_name})
        set_tests_properties(${target_name} PROPERTIES
            ENVIRONMENT "QT_QPA_PLATFORM=offscreen"
        )
    endfunction()

    washi_add_test(test_smoke tests/test_smoke.cpp)
    washi_add_test(test_config_identity tests/test_config_identity.cpp)
    washi_add_test(test_storage tests/test_storage.cpp)
    washi_add_test(test_single_instance tests/test_single_instance.cpp)
    washi_add_test(test_autostart tests/test_autostart.cpp)
    washi_add_test(test_x11_xcursor_motion tests/test_x11_xcursor_motion.cpp)
    washi_add_test(test_theme_utils_shadow tests/test_theme_utils_shadow.cpp)
    washi_add_test(test_chrome_widgets tests/test_chrome_widgets.cpp)
    washi_add_test(test_stylesheet_scoping tests/test_stylesheet_scoping.cpp)
    target_link_libraries(test_stylesheet_scoping PRIVATE washi_app_ui)
    target_compile_definitions(test_stylesheet_scoping PRIVATE
        WASHI_SRC_DIR="${CMAKE_CURRENT_SOURCE_DIR}/src"
    )
    washi_add_test(test_richtext_and_editor tests/test_richtext_and_editor.cpp)

    washi_add_test(test_collapsed_circle tests/test_collapsed_circle.cpp)
    target_link_libraries(test_collapsed_circle PRIVATE washi_note_ui)

    washi_add_test(test_note_widgets tests/test_note_widgets.cpp)
    target_link_libraries(test_note_widgets PRIVATE washi_note_ui)

    washi_add_test(test_note_window tests/test_note_window.cpp)
    target_link_libraries(test_note_window PRIVATE washi_note_ui)

    washi_add_test(test_decorator_picker tests/test_decorator_picker.cpp)
    target_link_libraries(test_decorator_picker PRIVATE washi_app_ui)

    washi_add_test(test_notes_list tests/test_notes_list.cpp)
    target_link_libraries(test_notes_list PRIVATE washi_app_ui)

    washi_add_test(test_dialogs tests/test_dialogs.cpp)
    target_link_libraries(test_dialogs PRIVATE washi_app_ui)

    washi_add_test(test_tray_manager tests/test_tray_manager.cpp)
    target_link_libraries(test_tray_manager PRIVATE washi_app_ui)
endif()

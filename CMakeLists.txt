cmake_minimum_required(VERSION 3.21)
project(Reviewnicorn VERSION 0.1.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

# Turn this off to build only the logic and its tests, which need no graphical Qt modules.
option(REVIEWNICORN_BUILD_APP "Build the application, not just its core library and tests" ON)
# Development/testing environment variables (REVIEWNICORN_*) are ignored unless this is ON.
# The ./dev script turns it on; release builds should leave it off.
option(REVIEWNICORN_DEV_AIDS "Honour REVIEWNICORN_* development environment variables" OFF)

find_package(Qt6 6.7 REQUIRED COMPONENTS Core Network Test)
if(REVIEWNICORN_BUILD_APP)
    find_package(Qt6 6.7 REQUIRED COMPONENTS Gui Qml Quick QuickControls2 Svg)
endif()
qt_standard_project_setup(REQUIRES 6.7)
if(QT_KNOWN_POLICY_QTP0004)
    qt_policy(SET QTP0004 NEW)
endif()

if(MSVC)
    add_compile_options(/W4 /utf-8)
else()
    add_compile_options(-Wall -Wextra)
endif()

# Everything that isn't user interface: the models, diff logic, GitHub client and subprocess plumbing.
add_library(rncore STATIC
    src/core/analysis.cpp src/core/analysis.h
    src/core/codeowners.cpp src/core/codeowners.h
    src/core/diff.cpp src/core/diff.h
    src/core/highlighter.cpp src/core/highlighter.h
    src/core/models.cpp src/core/models.h
    src/core/prompts.cpp src/core/prompts.h
    src/core/task.h
    src/services/claude.cpp src/services/claude.h
    src/services/github.cpp src/services/github.h
    src/services/repomanager.cpp src/services/repomanager.h
    src/services/shell.cpp src/services/shell.h
)
target_include_directories(rncore PUBLIC src/core src/services)
target_link_libraries(rncore PUBLIC Qt6::Core Qt6::Network)

if(REVIEWNICORN_BUILD_APP)
qt_add_executable(reviewnicorn
    src/app/appmodel.cpp src/app/appmodel.h
    src/app/asksession.cpp src/app/asksession.h
    src/app/diffview.cpp src/app/diffview.h
    src/app/html.cpp src/app/html.h
    src/app/imageproviders.cpp src/app/imageproviders.h
    src/app/listmodel.cpp src/app/listmodel.h
    src/app/main.cpp
    src/app/notifier.cpp src/app/notifier.h
    src/app/prefs.cpp src/app/prefs.h
    src/app/prstore.cpp src/app/prstore.h
    src/app/richtext.cpp src/app/richtext.h
    src/app/safeimage.cpp src/app/safeimage.h
    src/app/theme.cpp src/app/theme.h
)

file(GLOB ICON_FILES RELATIVE ${CMAKE_CURRENT_SOURCE_DIR} CONFIGURE_DEPENDS icons/*.svg)
file(GLOB QML_SOURCES RELATIVE ${CMAKE_CURRENT_SOURCE_DIR} CONFIGURE_DEPENDS qml/*.qml qml/*.js)

qt_add_qml_module(reviewnicorn
    URI Reviewnicorn
    VERSION 1.0
    QML_FILES
        ${QML_SOURCES}
    RESOURCES
        ${ICON_FILES}
        resources/AppIcon.png
        resources/github-markdown-light.css
        resources/github-markdown-dark.css
)

set(REVIEWNICORN_PLIST_TEMPLATE "${CMAKE_CURRENT_SOURCE_DIR}/resources/Info.plist.in")
set_target_properties(reviewnicorn PROPERTIES
    OUTPUT_NAME Reviewnicorn
    # The QML module already has a folder called Reviewnicorn in the build directory.
    RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin
    WIN32_EXECUTABLE TRUE
    MACOSX_BUNDLE TRUE
    MACOSX_BUNDLE_BUNDLE_NAME Reviewnicorn
    MACOSX_BUNDLE_BUNDLE_VERSION ${PROJECT_VERSION}
    MACOSX_BUNDLE_GUI_IDENTIFIER dev.reviewnicorn.app
    MACOSX_BUNDLE_SHORT_VERSION_STRING ${PROJECT_VERSION}
    MACOSX_BUNDLE_INFO_PLIST "${REVIEWNICORN_PLIST_TEMPLATE}"
)
if(APPLE)
    # The icon Finder and the Dock show. Made by scripts/make-icon.py.
    set(reviewnicorn_icon "${CMAKE_CURRENT_SOURCE_DIR}/resources/AppIcon.icns")
    set_source_files_properties("${reviewnicorn_icon}" PROPERTIES MACOSX_PACKAGE_LOCATION Resources)
    target_sources(reviewnicorn PRIVATE "${reviewnicorn_icon}")
    set_target_properties(reviewnicorn PROPERTIES MACOSX_BUNDLE_ICON_FILE AppIcon.icns)
    # Keep a build-time copy of Info.plist so the bundle is repaired after clean/reconfigure gaps, rather
    # than ending up empty or missing. macOS caches the icon by bundle; touching the bundle and
    # re-registering it makes an incremental build pick up a changed icon without ./dev clean.
    set(MACOSX_BUNDLE_BUNDLE_NAME "Reviewnicorn")
    set(MACOSX_BUNDLE_GUI_IDENTIFIER "dev.reviewnicorn.app")
    set(MACOSX_BUNDLE_EXECUTABLE_NAME "Reviewnicorn")
    set(MACOSX_BUNDLE_BUNDLE_VERSION "${PROJECT_VERSION}")
    set(MACOSX_BUNDLE_SHORT_VERSION_STRING "${PROJECT_VERSION}")
    set(MACOSX_BUNDLE_ICON_FILE "AppIcon.icns")
    set(MACOSX_BUNDLE_COPYRIGHT "")
    set(MACOSX_BUNDLE_INFO_PLIST_CONFIGURED "${CMAKE_CURRENT_BINARY_DIR}/ReviewnicornInfo.plist")
    configure_file("${REVIEWNICORN_PLIST_TEMPLATE}" "${MACOSX_BUNDLE_INFO_PLIST_CONFIGURED}")
    find_program(REVIEWNICORN_LSREGISTER lsregister
        PATHS
            "/System/Library/Frameworks/CoreServices.framework/Frameworks/LaunchServices.framework/Support"
            "/System/Library/Frameworks/CoreServices.framework/Versions/A/Frameworks/LaunchServices.framework/Versions/A/Support")
    set(refresh_commands
        COMMAND "${CMAKE_COMMAND}" -E rm -f "$<TARGET_BUNDLE_DIR:reviewnicorn>/Contents/Info.plist"
        COMMAND "${CMAKE_COMMAND}" -E copy "${MACOSX_BUNDLE_INFO_PLIST_CONFIGURED}" "$<TARGET_BUNDLE_DIR:reviewnicorn>/Contents/Info.plist"
        COMMAND "${CMAKE_COMMAND}" -E touch "$<TARGET_BUNDLE_DIR:reviewnicorn>")
    if(REVIEWNICORN_LSREGISTER)
        list(APPEND refresh_commands COMMAND "${REVIEWNICORN_LSREGISTER}" -f "$<TARGET_BUNDLE_DIR:reviewnicorn>")
    endif()
    add_custom_target(reviewnicorn_bundle ALL
        ${refresh_commands}
        COMMENT "Refreshing the macOS app bundle"
        DEPENDS reviewnicorn
        VERBATIM)
endif()
target_include_directories(reviewnicorn PRIVATE src/app)
if(REVIEWNICORN_DEV_AIDS)
    target_compile_definitions(reviewnicorn PRIVATE REVIEWNICORN_DEV_AIDS=1)
endif()
# md4c turns Markdown into HTML, for Claude's answers. A copy of release 0.5.2 (MIT).
add_library(md4c STATIC third_party/md4c/md4c.c third_party/md4c/md4c-html.c third_party/md4c/entity.c)
target_include_directories(md4c PUBLIC third_party/md4c)

# litehtml lays out GitHub's HTML (src/app/richtext.cpp). A pinned copy: see third_party/litehtml/VERSION.txt.
set(LITEHTML_ENABLE_LINT OFF CACHE BOOL "" FORCE)
add_subdirectory(third_party/litehtml EXCLUDE_FROM_ALL)
target_link_libraries(reviewnicorn PRIVATE rncore litehtml md4c Qt6::Gui Qt6::Qml Qt6::Quick Qt6::QuickControls2 Qt6::Svg)
endif()

enable_testing()
qt_add_executable(coretests tests/coretests.cpp)
target_link_libraries(coretests PRIVATE rncore Qt6::Test)
add_test(NAME coretests COMMAND coretests)

if(REVIEWNICORN_BUILD_APP AND NOT APPLE AND NOT WIN32)
    include(GNUInstallDirs)
    install(TARGETS reviewnicorn RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
endif()

cmake_minimum_required(VERSION 3.28)
# On a Mac /usr/bin/make runs Xcode's make, which the Makefiles then call by its real
# path; with Xcode on a volume whose name has a space ("External Apps") that path
# splits ("make: /Volumes/External: Permission denied"). The developer folder as
# xcode-select names it (/Applications/Xcode.app, a link) has none, so make is taken
# from there.
if(CMAKE_HOST_APPLE AND CMAKE_GENERATOR MATCHES "Makefiles" AND NOT CMAKE_MAKE_PROGRAM)
    execute_process(COMMAND xcode-select -p OUTPUT_VARIABLE AG_DEVELOPER_DIR
                    OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
    if(AG_DEVELOPER_DIR AND NOT AG_DEVELOPER_DIR MATCHES " " AND EXISTS "${AG_DEVELOPER_DIR}/usr/bin/make")
        set(CMAKE_MAKE_PROGRAM "${AG_DEVELOPER_DIR}/usr/bin/make" CACHE FILEPATH "make, by a path without spaces")
    endif()
endif()
project(ArmourGeddon VERSION 1.0.0 LANGUAGES C CXX)
if(WIN32)
    enable_language(RC)
endif()

# Phones and tablets: iOS (CMAKE_SYSTEM_NAME iOS, Xcode generator) and Android (the
# NDK's toolchain, from platform/android's Gradle project)
if(CMAKE_SYSTEM_NAME STREQUAL "iOS" OR ANDROID)
    set(AG_MOBILE ON)
endif()

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
# one self-contained executable on Windows: no Visual C++ runtime to install
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

# The recompiled programs are generated from the original executables by
# tools/recomp/lift.py (see README) into build/recomp. They are derived from the game, so
# the public repository does not have them; the private one keeps a copy in gen/recomp,
# used when build/recomp has none.
if(EXISTS "${CMAKE_SOURCE_DIR}/build/recomp/armour_blocks.c" OR NOT EXISTS "${CMAKE_SOURCE_DIR}/gen/recomp/armour_blocks.c")
    set(AG_RECOMP_DEFAULT "${CMAKE_SOURCE_DIR}/build/recomp")
else()
    set(AG_RECOMP_DEFAULT "${CMAKE_SOURCE_DIR}/gen/recomp")
endif()
set(AG_RECOMP_DIR "${AG_RECOMP_DEFAULT}" CACHE PATH "Generated recompiled programs")
set(AG_BLOCKS)
foreach(program armour film psyg)
    if(NOT EXISTS "${AG_RECOMP_DIR}/${program}_blocks.c")
        message(FATAL_ERROR "${AG_RECOMP_DIR}/${program}_blocks.c not found: run tools/recomp/lift.py first")
    endif()
    list(APPEND AG_BLOCKS "${AG_RECOMP_DIR}/${program}_blocks.c")
endforeach()

# The original game's files, built into the executable (src/platform/gamefiles.h): the
# three programs of the 1992 retail release. ARMOUR.EXE (the launcher), SOUND.EXE (the
# sound setup) and RUN.BAT are not needed: launcher.c does their work. Empty
# AG_GAME_FILES builds without them; the game is then read from a game folder.
set(AG_GAME_FILES "${CMAKE_SOURCE_DIR}/_references/armour-geddon/dos/install-dosbox" CACHE PATH
    "Folder with the original ARMOUR, FILM and PSYG to build in (empty: none)")
set(AG_GAME_NAMES ARMOUR FILM PSYG)
set(AG_GAME_C "${CMAKE_BINARY_DIR}/game_files.c")
set(AG_GAME_DEPS)
if(AG_GAME_FILES)
    foreach(name IN LISTS AG_GAME_NAMES)
        if(NOT EXISTS "${AG_GAME_FILES}/${name}")
            message(FATAL_ERROR "${AG_GAME_FILES}/${name} not found (set AG_GAME_FILES, or empty to build without the game)")
        endif()
        list(APPEND AG_GAME_DEPS "${AG_GAME_FILES}/${name}")
    endforeach()
endif()
string(REPLACE ";" "," AG_GAME_LIST "${AG_GAME_NAMES}")
add_custom_command(OUTPUT "${AG_GAME_C}"
    COMMAND ${CMAKE_COMMAND} "-DDIR=${AG_GAME_FILES}" "-DNAMES=${AG_GAME_LIST}" "-DOUT=${AG_GAME_C}"
            -P "${CMAKE_SOURCE_DIR}/cmake/embed_game.cmake"
    DEPENDS ${AG_GAME_DEPS} "${CMAKE_SOURCE_DIR}/cmake/embed_game.cmake"
    COMMENT "Building the game's files in")

if(WIN32)
    add_compile_definitions(_CRT_SECURE_NO_WARNINGS)   # the standard C library, as on other systems
endif()
if(MSVC)
    add_compile_options(/W3 /utf-8)
else()
    add_compile_options(-Wall -Wno-unused-function)
endif()

# AdLib emulation: ymfm (BSD-3-Clause), pinned to a commit (the project has no tags)
include(FetchContent)
FetchContent_Declare(ymfm
    GIT_REPOSITORY https://github.com/aaronsgiles/ymfm.git
    GIT_TAG 81aec25ccbb98f4873a255f7551ac4dadac59b4a
    SOURCE_SUBDIR none)
FetchContent_MakeAvailable(ymfm)
add_library(ag_ymfm STATIC "${ymfm_SOURCE_DIR}/src/ymfm_opl.cpp" "${ymfm_SOURCE_DIR}/src/ymfm_adpcm.cpp"
    "${ymfm_SOURCE_DIR}/src/ymfm_pcm.cpp")
target_include_directories(ag_ymfm PUBLIC "${ymfm_SOURCE_DIR}/src")
target_compile_features(ag_ymfm PUBLIC cxx_std_14)

# Roland MT-32 / CM-32L emulation: Munt's mt32emu (LGPL 2.1+), built as a shared library
# so it stays replaceable; it needs the player's ROM files at run time.
# On iOS it is linked statically: an app there cannot load a library it does not carry
# signed, so the library could not be replaced anyway.
if(CMAKE_SYSTEM_NAME STREQUAL "iOS")
    set(libmt32emu_SHARED OFF CACHE BOOL "" FORCE)
else()
    set(libmt32emu_SHARED ON CACHE BOOL "" FORCE)
endif()
set(libmt32emu_CPP_INTERFACE OFF CACHE BOOL "" FORCE)
set(mt32emu_BUILD_TESTING OFF CACHE BOOL "" FORCE)
set(libmt32emu_WITH_VERSION_TAGGING OFF CACHE BOOL "" FORCE)
set(libmt32emu_REQUIRE_ANSI OFF CACHE BOOL "" FORCE)   # -ansi breaks clang with the MSVC headers
FetchContent_Declare(munt
    GIT_REPOSITORY https://github.com/munt/munt.git
    GIT_TAG libmt32emu_2_8_3
    GIT_SHALLOW TRUE
    SOURCE_SUBDIR mt32emu
    EXCLUDE_FROM_ALL)                   # built because the game links it; not installed
FetchContent_MakeAvailable(munt)
# the DLL next to the executables, so they find it (on Android, where Gradle packages it)
if(NOT ANDROID)
    set_target_properties(mt32emu PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}"
        LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}")
endif()

add_library(ag_core STATIC
    src/recomp/rt.c
    src/recomp/interp.c
    src/platform/pc.c
    src/platform/gamefiles.c
    "${AG_GAME_C}"
    src/platform/vga.c
    src/platform/opl.cpp
    src/platform/sb.c
    src/platform/mt32.c
    src/launcher.c
    src/game/natives.c
    src/game/lzss.c
    src/game/loader.c
    src/game/files.c
    src/game/cache.c
    src/game/pictures.c
    src/game/hardware.c
    src/game/buttons.c
    src/game/pointer.c
    src/game/driver.c
    src/game/text.c
    src/game/console.c
    src/game/sound.c
    src/game/equipment.c
    src/game/screens.c
    src/game/vector.c
    src/game/objects.c
    src/game/clock.c
    src/game/daylight.c
    src/game/bridges.c
    src/game/clip.c
    src/game/film.c
    src/game/fixes.c
    src/game/controls.c
    src/game/enhanced.c
    src/game/alloc_plan.c
    src/game/modeswitch.c
    src/game/mode_map.c
    ${AG_BLOCKS})
target_include_directories(ag_core PUBLIC src src/recomp)
target_link_libraries(ag_core PUBLIC ag_ymfm MT32Emu::mt32emu)
if(MSVC)
    # the generated files are huge translation units
    set_source_files_properties(${AG_BLOCKS} PROPERTIES COMPILE_OPTIONS "/bigobj")
endif()

if(NOT AG_MOBILE)
    add_executable(ag_headless src/headless.c)
    target_link_libraries(ag_headless PRIVATE ag_core)
endif()

# ---- the game: SDL3 front end -------------------------------------------------
# macOS always links its own static copy, so the .app doesn't depend on a Homebrew SDL
if(NOT APPLE AND NOT ANDROID)
    find_package(SDL3 CONFIG QUIET)
endif()
if(NOT SDL3_FOUND)
    if(ANDROID)                         # SDL's Java activity loads libSDL3.so
        set(SDL_SHARED ON CACHE BOOL "" FORCE)
        set(SDL_STATIC OFF CACHE BOOL "" FORCE)
    else()
        set(SDL_SHARED OFF CACHE BOOL "" FORCE)
        set(SDL_STATIC ON CACHE BOOL "" FORCE)
    endif()
    set(SDL_TEST_LIBRARY OFF CACHE BOOL "" FORCE)
    FetchContent_Declare(SDL3
        GIT_REPOSITORY https://github.com/libsdl-org/SDL.git
        GIT_TAG release-3.4.18
        GIT_SHALLOW TRUE)
    FetchContent_MakeAvailable(SDL3)
endif()

if(ANDROID)
    # SDL's Java activity loads the game as libmain.so
    add_library(armour-geddon SHARED src/main_sdl.c src/touch_sdl.c src/gamepad_sdl.c src/crt.c)
    set_target_properties(armour-geddon PROPERTIES OUTPUT_NAME main)
else()
    add_executable(armour-geddon src/main_sdl.c src/touch_sdl.c src/gamepad_sdl.c src/crt.c)
endif()
if(AG_MOBILE)       # ag_headless's main as a test mode of the app (AG_HEADLESS=1)
    target_sources(armour-geddon PRIVATE src/headless.c)
    set_source_files_properties(src/headless.c PROPERTIES COMPILE_DEFINITIONS main=headless_main)
endif()
target_link_libraries(armour-geddon PRIVATE ag_core SDL3::SDL3)
if(WIN32)
    # the system menu and the About box (src/platform/win/host_win.c); the About box shows the
    # licences of the third-party code from the program's resources, which licenses.rc embeds
    set(AG_LGPL_TXT "${munt_SOURCE_DIR}/mt32emu/COPYING.LESSER.txt")
    set(AG_MT32_AUTHORS_TXT "${munt_SOURCE_DIR}/mt32emu/AUTHORS.txt")
    set(AG_SDL_LICENSE_TXT "${CMAKE_SOURCE_DIR}/src/platform/win/SDL-LICENSE.txt")   # SDL's LICENSE.txt
    set(AG_YMFM_LICENSE_TXT "${ymfm_SOURCE_DIR}/LICENSE")
    configure_file(src/platform/win/licenses.rc.in "${CMAKE_BINARY_DIR}/licenses.rc" @ONLY)
    target_sources(armour-geddon PRIVATE src/platform/win/armour-geddon.rc "${CMAKE_BINARY_DIR}/licenses.rc"
        src/platform/win/host_win.c)
    target_compile_definitions(armour-geddon PRIVATE
        AG_VERSION_STR="${PROJECT_VERSION_MAJOR}.${PROJECT_VERSION_MINOR}")
    target_link_libraries(armour-geddon PRIVATE comctl32 dwmapi uxtheme shell32)
    set_target_properties(armour-geddon PROPERTIES WIN32_EXECUTABLE TRUE)     # no console window
endif()
if(CMAKE_SYSTEM_NAME STREQUAL "iOS")
    # the icon as an asset catalog, made from assets/icon/ios
    set(AG_XCASSETS "${CMAKE_BINARY_DIR}/Assets.xcassets")
    configure_file(assets/icon/ios/AppIcon-1024.png "${AG_XCASSETS}/AppIcon.appiconset/AppIcon-1024.png" COPYONLY)
    file(WRITE "${AG_XCASSETS}/Contents.json" "{\"info\":{\"version\":1,\"author\":\"xcode\"}}\n")
    file(WRITE "${AG_XCASSETS}/AppIcon.appiconset/Contents.json" "{\"images\":[{\"filename\":\"AppIcon-1024.png\",\"idiom\":\"universal\",\"platform\":\"ios\",\"size\":\"1024x1024\"}],\"info\":{\"version\":1,\"author\":\"xcode\"}}\n")
    target_sources(armour-geddon PRIVATE "${AG_XCASSETS}")
    set_source_files_properties("${AG_XCASSETS}" PROPERTIES MACOSX_PACKAGE_LOCATION Resources)
    set(AG_BUNDLE_ID "com.buyukcaglar.armour-geddon" CACHE STRING "iOS bundle identifier")
    set(AG_DEVELOPMENT_TEAM "" CACHE STRING "Apple development team ID for signing (empty: simulator / unsigned)")
    set_target_properties(armour-geddon PROPERTIES MACOSX_BUNDLE TRUE
        MACOSX_BUNDLE_INFO_PLIST "${CMAKE_SOURCE_DIR}/src/platform/ios/Info.plist.in"
        MACOSX_BUNDLE_BUNDLE_NAME "Armour-Geddon" MACOSX_BUNDLE_GUI_IDENTIFIER "${AG_BUNDLE_ID}"
        MACOSX_BUNDLE_SHORT_VERSION_STRING "${PROJECT_VERSION}" MACOSX_BUNDLE_BUNDLE_VERSION "${PROJECT_VERSION}"
        XCODE_ATTRIBUTE_PRODUCT_BUNDLE_IDENTIFIER "${AG_BUNDLE_ID}"
        XCODE_ATTRIBUTE_ASSETCATALOG_COMPILER_APPICON_NAME AppIcon
        XCODE_ATTRIBUTE_TARGETED_DEVICE_FAMILY "1,2"
        XCODE_ATTRIBUTE_DEVELOPMENT_TEAM "${AG_DEVELOPMENT_TEAM}"
        XCODE_ATTRIBUTE_CODE_SIGN_STYLE Automatic)
elseif(APPLE)
    set_source_files_properties(assets/icon/armour-geddon.icns PROPERTIES MACOSX_PACKAGE_LOCATION Resources)
    target_sources(armour-geddon PRIVATE assets/icon/armour-geddon.icns)
    set_target_properties(armour-geddon PROPERTIES MACOSX_BUNDLE TRUE MACOSX_BUNDLE_ICON_FILE armour-geddon.icns
        MACOSX_BUNDLE_BUNDLE_NAME "Armour-Geddon" MACOSX_BUNDLE_GUI_IDENTIFIER "com.buyukcaglar.armour-geddon"
        MACOSX_BUNDLE_SHORT_VERSION_STRING "${PROJECT_VERSION}" MACOSX_BUNDLE_BUNDLE_VERSION "${PROJECT_VERSION}"
        BUILD_RPATH "@executable_path/../Frameworks" INSTALL_RPATH "@executable_path/../Frameworks")
    # mt32emu's dylib goes into the bundle
    add_custom_command(TARGET armour-geddon POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_BUNDLE_CONTENT_DIR:armour-geddon>/Frameworks"
        COMMAND ${CMAKE_COMMAND} -E copy "$<TARGET_SONAME_FILE:mt32emu>" "$<TARGET_BUNDLE_CONTENT_DIR:armour-geddon>/Frameworks/")
endif()

# ---- package: the program and how to use it; the game files come from the player's copy
# (desktop only: the iOS app is installed from Xcode, the Android one by Gradle)
if(AG_MOBILE)
    return()
endif()
install(TARGETS armour-geddon RUNTIME DESTINATION . BUNDLE DESTINATION .)
if(WIN32)
    install(FILES $<TARGET_FILE:mt32emu> DESTINATION .)
endif()
install(FILES "${munt_SOURCE_DIR}/mt32emu/COPYING.LESSER.txt" DESTINATION licenses RENAME mt32emu-LGPL-2.1.txt)
install(FILES "${munt_SOURCE_DIR}/mt32emu/AUTHORS.txt" DESTINATION licenses RENAME mt32emu-AUTHORS.txt)
install(FILES docs/PLAYING.txt DESTINATION .)
install(FILES LICENSE DESTINATION . RENAME LICENSE.txt)
# RecompLauncher (recomplauncher.com) reads how to start the program from this file
install(FILES recomplauncher.json DESTINATION .)
set(CPACK_PACKAGE_NAME "armour-geddon")
set(CPACK_PACKAGE_VERSION "${PROJECT_VERSION}")
if(WIN32)
    # one name for every release, as launchers look for it (launcher/setup.ps1)
    set(CPACK_PACKAGE_FILE_NAME "armour-geddon-Windows")
endif()
set(CPACK_GENERATOR "ZIP")
set(CPACK_INCLUDE_TOPLEVEL_DIRECTORY OFF)
include(CPack)

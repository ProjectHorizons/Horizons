# The first-run launcher (launcher/, README "Installation"), included by the top CMakeLists.txt. No game code: SDL3
# (window, file dialogs, processes) and Dear ImGui drawn with SDL_Renderer, so it needs neither the Vulkan SDK nor
# MoltenVK to show its pages. Dear ImGui comes from NX_IMGUI_DIR, or is downloaded here on a fresh checkout.
if(ANDROID)
    # SDL's own release for Android, unpacked (tools/android/build_android.sh): headers and libSDL3.so
    set(NX_SDL3_ANDROID "" CACHE PATH "Folder of SDL3-<version>.aar, unpacked")
    if(EXISTS "${NX_SDL3_ANDROID}/prefab/modules")
        add_library(SDL3::SDL3 SHARED IMPORTED)
        set_target_properties(SDL3::SDL3 PROPERTIES
            IMPORTED_LOCATION "${NX_SDL3_ANDROID}/prefab/modules/SDL3-shared/libs/android.${ANDROID_ABI}/libSDL3.so"
            INTERFACE_INCLUDE_DIRECTORIES "${NX_SDL3_ANDROID}/prefab/modules/SDL3-Headers/include")
        set(SDL3_FOUND TRUE)
    endif()
else()
    find_package(SDL3 QUIET CONFIG)
endif()
if(NOT SDL3_FOUND)
    message(STATUS "SDL3 not found: no launcher (install SDL3, or -DCMAKE_PREFIX_PATH=<its install prefix>)")
    return()
endif()
find_package(Threads REQUIRED)

set(NX_LAUNCHER_IMGUI "${NX_IMGUI_DIR}")
if(NOT EXISTS "${NX_LAUNCHER_IMGUI}/backends/imgui_impl_sdlrenderer3.cpp")
    include(FetchContent)
    FetchContent_Declare(nx_imgui URL https://github.com/ocornut/imgui/archive/refs/tags/v1.91.9.tar.gz)
    FetchContent_MakeAvailable(nx_imgui)  # no CMakeLists.txt in it: only downloaded
    set(NX_LAUNCHER_IMGUI "${nx_imgui_SOURCE_DIR}")
endif()

set(NX_LAUNCHER_SOURCES
    launcher/main.cpp launcher/pages.cpp launcher/home_page.cpp launcher/settings_pages.cpp launcher/online_page.cpp launcher/credits_page.cpp launcher/library.cpp launcher/first_run.cpp launcher/prepare_page.cpp launcher/prep_picks.cpp launcher/rows.cpp launcher/files.cpp launcher/ini.cpp launcher/phone.cpp
    launcher/cpu_check.cpp launcher/prepare_job.cpp
    runtime/src/net/ldn_lan.cpp
    runtime/src/net/ldn_room_join.cpp  # the Online page's test of the Eden room settings
    runtime/src/net/rustendo_client.cpp
    runtime/src/net/rustendo.cpp
    runtime/src/net/rustendo_http.cpp
    runtime/src/util/run_process.cpp
    launcher/save_log_stub.cpp
    runtime/src/diag/bug_report.cpp  # Report a problem (Credits), of the game's runs from here
    runtime/src/saves/saves.cpp  # the saves found on this computer (Import save); nx::plat::data_root is the launcher's
    runtime/src/ui/theme.cpp runtime/src/ui/i18n.cpp runtime/src/ui/ui_cjk_font.cpp
    runtime/src/ui/settings_catalog.cpp
    $<$<PLATFORM_ID:Windows>:${CMAKE_SOURCE_DIR}/assets/projecthorizons.rc>
    $<$<PLATFORM_ID:Windows>:${CMAKE_SOURCE_DIR}/assets/projecthorizons.manifest>
    ${NX_LAUNCHER_IMGUI}/imgui.cpp ${NX_LAUNCHER_IMGUI}/imgui_draw.cpp ${NX_LAUNCHER_IMGUI}/imgui_tables.cpp
    ${NX_LAUNCHER_IMGUI}/imgui_widgets.cpp ${NX_LAUNCHER_IMGUI}/backends/imgui_impl_sdl3.cpp
    ${NX_LAUNCHER_IMGUI}/backends/imgui_impl_sdlrenderer3.cpp)
if(ANDROID)  # a library SDL's activity loads (android/java Launcher), apart from the player's libacnh.so
    add_library(projecthorizons_launcher SHARED ${NX_LAUNCHER_SOURCES} launcher/android.cpp runtime/src/platform/android_java.cpp)
else()
    add_executable(projecthorizons_launcher WIN32 ${NX_LAUNCHER_SOURCES}
        launcher/pipeline.cpp launcher/desktop.cpp runtime/src/platform/app_icon.cpp)
endif()
# The launcher's fonts (assets/fonts), compiled in as byte arrays so no release has to ship them: Fredoka for titles
# and buttons, Nunito for text (SIL OFL), the look of ACNHRecomp-Importer; and Lucide's icons (ISC), the launcher's
# 24 of them only: Lucide-launcher.ttf is lucide-static 1.74.0's lucide.ttf subset with fontTools to their codepoints
# (runtime/src/ui/IconsLucide.h, from IconFontCppHeaders), without its GSUB/GPOS/GDEF tables.
set(NX_LAUNCHER_GEN "${CMAKE_BINARY_DIR}/launcher_gen")
foreach(font Fredoka-600 Nunito-700 Lucide-launcher)
    set(ttf "${CMAKE_SOURCE_DIR}/assets/fonts/${font}.ttf")
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${ttf}")
    string(REPLACE "-" "_" var "k${font}")
    file(READ "${ttf}" hex HEX)
    string(REGEX REPLACE "([0-9a-f][0-9a-f])" "0x\\1," hex "${hex}")
    file(WRITE "${NX_LAUNCHER_GEN}/${font}.tmp" "static const unsigned char ${var}[] = {${hex}};\n")
    configure_file("${NX_LAUNCHER_GEN}/${font}.tmp" "${NX_LAUNCHER_GEN}/${font}.inc" COPYONLY)
endforeach()
if(ANDROID)
    set_target_properties(projecthorizons_launcher PROPERTIES OUTPUT_NAME acnh_launcher CXX_VISIBILITY_PRESET hidden)
    target_link_libraries(projecthorizons_launcher PRIVATE android log)
    # 16 KB page alignment, as the app's other libraries
    target_link_options(projecthorizons_launcher PRIVATE -Wl,-z,max-page-size=16384 -Wl,--gc-sections -Wl,--exclude-libs,ALL)
else()
    set_target_properties(projecthorizons_launcher PROPERTIES OUTPUT_NAME "Project Horizons Launcher")
endif()
target_include_directories(projecthorizons_launcher PRIVATE launcher runtime/src runtime/include ${NX_LAUNCHER_IMGUI}
    ${NX_LAUNCHER_GEN})
nx_ui_icons(projecthorizons_launcher "${NX_LAUNCHER_GEN}")
# No /arch:AVX2 (the top CMakeLists.txt adds it on Windows) in the launcher and the libraries it links: on a CPU
# without AVX2 it must start, and tell the player why the game cannot run (cpu_check.cpp), instead of crashing.
foreach(t projecthorizons_launcher nx_save_storage nx_mod_manager enet)
    get_target_property(opts ${t} COMPILE_OPTIONS)
    if(opts)
        list(REMOVE_ITEM opts /arch:AVX2)
        set_target_properties(${t} PROPERTIES COMPILE_OPTIONS "${opts}")
    endif()
endforeach()
target_link_libraries(projecthorizons_launcher PRIVATE SDL3::SDL3 Threads::Threads nx_save_storage nx_mod_manager enet)
if(WIN32)
    target_link_libraries(projecthorizons_launcher PRIVATE ole32 shell32 uuid ws2_32 bcrypt advapi32 winmm)  # desktop + Rustendo PKCE; ENet
endif()
# A release build (.github/workflows/build.yml) names its version: git describe would give the previous tag when the
# packages are built before the release's tag exists.
if("$ENV{NX_RELEASE_VERSION}" MATCHES "^v?[0-9]+\\.[0-9]+")
    set(NX_LAUNCHER_DESCRIBE "$ENV{NX_RELEASE_VERSION}")
else()
    execute_process(COMMAND git describe --always --dirty WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
                    OUTPUT_VARIABLE NX_LAUNCHER_DESCRIBE OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
endif()
if(NOT NX_LAUNCHER_DESCRIBE)
    set(NX_LAUNCHER_DESCRIBE "dev")
endif()
# NX_LAUNCHER_SOURCE_DIR: where tools/setup_acnh.py is when the launcher runs from its build folder.
target_compile_definitions(projecthorizons_launcher PRIVATE NX_HAVE_SDL3 NX_LAUNCHER_UI NX_LAUNCHER_SOURCE_DIR="${CMAKE_SOURCE_DIR}")
# Only on the files that show it, so a new commit recompiles those alone (CI's compiler cache, build.yml).
set_property(SOURCE launcher/main.cpp launcher/desktop.cpp launcher/android.cpp launcher/prepare_job.cpp runtime/src/diag/bug_report.cpp APPEND PROPERTY
             COMPILE_DEFINITIONS NX_VERSION_STRING="${NX_LAUNCHER_DESCRIBE}")
if(WIN32)
    # SDL3.dll next to the launcher, so it starts from a double click (as the game, CMakeLists.txt).
    add_custom_command(TARGET projecthorizons_launcher POST_BUILD COMMAND ${CMAKE_COMMAND} -E copy_if_different
                       $<TARGET_FILE:SDL3::SDL3> $<TARGET_FILE_DIR:projecthorizons_launcher>)
endif()
if(MSVC)
    target_compile_options(projecthorizons_launcher PRIVATE /utf-8)
    target_compile_definitions(projecthorizons_launcher PRIVATE _CRT_SECURE_NO_WARNINGS
                               _SILENCE_CXX20_U8PATH_DEPRECATION_WARNING)
endif()

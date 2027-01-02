# The tests of runtime/, launcher/ and acnh/ (-DNX_TESTS=ON), run with ctest -j. prepare/ and modkit/ have their own.
#
# nx_test(<folder>/<name> [SOURCES <file>...] [INCLUDES <folder>...] [LIBS <library>...] [DEFS <NAME[=value]>...]
#         [ARGS <argument>...] [TIMEOUT <seconds>] [SKIP <exit code>] [BY_HAND])
# builds tests/<folder>/<name>_test.cpp with SOURCES and runs it as the test <name>. BY_HAND: only built.
find_package(Threads REQUIRED)
function(nx_test path)
    cmake_parse_arguments(T "BY_HAND" "TIMEOUT;SKIP" "SOURCES;INCLUDES;LIBS;DEFS;ARGS" ${ARGN})
    get_filename_component(name "${path}" NAME)
    add_executable(${name}_test tests/${path}_test.cpp ${T_SOURCES})
    target_include_directories(${name}_test PRIVATE tests runtime/src runtime/include ${T_INCLUDES})
    target_link_libraries(${name}_test PRIVATE Threads::Threads ${T_LIBS})
    target_compile_definitions(${name}_test PRIVATE ${T_DEFS})
    if(T_BY_HAND)
        return()
    endif()
    add_test(NAME ${name} COMMAND ${name}_test ${T_ARGS})
    if(T_TIMEOUT)
        set_tests_properties(${name} PROPERTIES TIMEOUT ${T_TIMEOUT})
    endif()
    if(T_SKIP)
        set_tests_properties(${name} PROPERTIES SKIP_RETURN_CODE ${T_SKIP})
    endif()
endfunction()

if(WIN32)
    set(nx_sockets ws2_32)
endif()

# ---- acnh ----
nx_test(acnh/added_icons INCLUDES acnh)
nx_test(acnh/edit_mouse INCLUDES acnh)
nx_test(acnh/furniture_cells INCLUDES acnh)
nx_test(acnh/wheel INCLUDES acnh SOURCES runtime/src/core/fps.cpp)

# ---- core ----
if(MSVC)
    set(nx_pp "/EP /std:c++20")  # one string: a list would reach cmake as separate arguments
    set(nx_pp_inc /I)
else()
    set(nx_pp "-E -P -std=c++20")
    set(nx_pp_inc -I)
endif()
set(nx_abi_test -DSRC=${CMAKE_SOURCE_DIR} -DWORK=${CMAKE_BINARY_DIR}/abi_text_test -DCXX=${CMAKE_CXX_COMPILER}
    "-DPP=${nx_pp}" -DINC=${nx_pp_inc})
add_test(NAME abi_text COMMAND ${CMAKE_COMMAND} ${nx_abi_test} -P ${CMAKE_CURRENT_LIST_DIR}/core/abi_text_test.cmake)
# the marks' mistakes, each of which must stop the build: an end mark missing, one alone, one inside a line
foreach(c unbalanced stray_end mid_line)
    add_test(NAME abi_text_${c} COMMAND ${CMAKE_COMMAND} ${nx_abi_test} -DCASE=${c}
             -P ${CMAKE_CURRENT_LIST_DIR}/core/abi_text_test.cmake)
    set_tests_properties(abi_text_${c} PROPERTIES PASS_REGULAR_EXPRESSION "nx ABI headers: ")
endforeach()
nx_test(core/config SOURCES runtime/src/core/config.cpp LIBS nx_save_storage DEFS NX_VERSION_STRING="test")
nx_test(core/fps)
nx_test(core/users SOURCES runtime/src/core/users.cpp LIBS nx_save_storage)
if(CMAKE_SYSTEM_PROCESSOR MATCHES "^(x86_64|amd64|AMD64)$" AND NOT MSVC)  # the fma of x86-64-v2 game libraries
    nx_test(core/soft_fma SOURCES prepare/gamelib/soft_fma.c INCLUDES prepare/gamelib)
    target_compile_options(soft_fma_test PRIVATE -ffp-contract=off)
endif()
if(CMAKE_CXX_COMPILER_ID MATCHES Clang)  # its vector types
    nx_test(core/vector)
endif()

# ---- input ----
nx_test(input/finger_queue)
nx_test(input/input_device)
nx_test(input/pad_choice)
nx_test(input/pad_keys)
nx_test(input/touch_layout SOURCES runtime/src/input/touch_layout.cpp)
# Needs the game's RomFS: glyph_font_test <data root>/extract/romfs [<out>].
nx_test(input/glyph_font BY_HAND INCLUDES "${NX_GEN_INC}" LIBS libzstd_static
        SOURCES runtime/src/input/glyph_font.cpp runtime/src/mods/nookkit.cpp runtime/src/net/online_flows.cpp
                runtime/src/mods/byml.cpp)

# ---- launcher ----
nx_test(launcher/android_folder INCLUDES launcher)
nx_test(launcher/discord_url INCLUDES launcher)
nx_test(launcher/launcher_ini SOURCES launcher/ini.cpp launcher/save_log_stub.cpp INCLUDES launcher LIBS nx_save_storage)
nx_test(launcher/launcher_nav INCLUDES launcher)
nx_test(launcher/launcher_touch INCLUDES launcher)
nx_test(launcher/prep_picks SOURCES launcher/prep_picks.cpp launcher/ini.cpp launcher/save_log_stub.cpp INCLUDES launcher
        LIBS nx_save_storage)
nx_test(launcher/shortcut INCLUDES launcher)
nx_test(launcher/update_url INCLUDES launcher)
find_package(Python3 COMPONENTS Interpreter QUIET)
if(Python3_Interpreter_FOUND)  # recomplauncher.json against the programs, settings and saves it names
    add_test(NAME recomplauncher COMMAND "${Python3_EXECUTABLE}" -I
             "${CMAKE_CURRENT_LIST_DIR}/launcher/recomplauncher_test.py" "${CMAKE_SOURCE_DIR}")
endif()

# ---- mods ----
nx_test(mods/byml SOURCES runtime/src/mods/byml.cpp)
nx_test(mods/detours SOURCES runtime/src/mods/detours.cpp INCLUDES modkit/include)
nx_test(mods/guest_path)
nx_test(mods/mod_import LIBS nx_mod_manager)
# These need the game's RomFS: byml_dump_test, nookkit_test <data root>/extract/romfs.
nx_test(mods/byml_dump BY_HAND SOURCES runtime/src/mods/byml.cpp)
nx_test(mods/nookkit BY_HAND INCLUDES "${NX_GEN_INC}" LIBS libzstd_static
        SOURCES runtime/src/mods/nookkit.cpp runtime/src/net/online_flows.cpp runtime/src/mods/byml.cpp)

# ---- net ----
nx_test(net/discord_join SOURCES runtime/src/net/discord_join.cpp)
nx_test(net/hostnet SOURCES runtime/src/hle/hle_hostnet.cpp LIBS ${nx_sockets})
nx_test(net/ldn_net LIBS ${nx_sockets})
nx_test(net/nex_watch SOURCES runtime/src/net/nex_watch.cpp)
nx_test(net/online_flows SOURCES runtime/src/net/online_flows.cpp runtime/src/mods/byml.cpp INCLUDES "${NX_GEN_INC}")
nx_test(net/online_join SOURCES runtime/src/net/online_join.cpp)
if(WIN32)
    set(nx_rustendo_libs ws2_32 bcrypt shell32)
endif()
nx_test(net/rustendo DEFS NX_LAUNCHER_UI LIBS ${nx_rustendo_libs}
        SOURCES runtime/src/net/rustendo_client.cpp runtime/src/net/rustendo.cpp runtime/src/net/rustendo_http.cpp
                runtime/src/util/run_process.cpp)

# ---- nfc ----
if(UNIX)  # Android's import; POSIX calls
    nx_test(nfc/amiibo_import SOURCES runtime/src/nfc/amiibo_import.cpp runtime/src/nfc/amiibo_decode.cpp)
endif()

# ---- nvn ----
nx_test(nvn/astc SOURCES runtime/src/nvn/texture/nvn_astc.cpp ARGS --selftest)
nx_test(nvn/call_ring TIMEOUT 60)  # a wake-up lost in a drain hangs
nx_test(nvn/change_table)
nx_test(nvn/copy_table)
nx_test(nvn/gpu_pick SOURCES runtime/src/nvn/vk/nvn_gpu_pick.cpp DEFS NX_GPU_PICK_STANDALONE)
nx_test(nvn/live_lists)
nx_test(nvn/pacing INCLUDES acnh)
nx_test(nvn/shader_cache DEFS NX_SHADERS_STANDALONE
        SOURCES runtime/src/nvn/shaders/nvn_shaders.cpp runtime/src/nvn/shaders/nvn_spirv_reflect.cpp)
nx_test(nvn/tiling SOURCES runtime/src/nvn/texture/nvn_tiling.cpp ARGS --selftest)
nx_test(nvn/write_back)
find_package(Vulkan QUIET)  # the GPU decoder against the CPU one: the loader, and a device to run on (else skipped)
if(Vulkan_FOUND)
    nx_test(nvn/astc_gpu SOURCES runtime/src/nvn/texture/nvn_astc.cpp LIBS Vulkan::Vulkan SKIP 77)
    nx_test(nvn/bc SOURCES runtime/src/nvn/texture/nvn_bc.cpp LIBS Vulkan::Vulkan)
    nx_test(nvn/nan_coords SOURCES runtime/src/nvn/shaders/nvn_spirv_nan.cpp LIBS Vulkan::Vulkan)
endif()

# ---- platform ----
nx_test(platform/driver_trial SOURCES launcher/save_log_stub.cpp LIBS nx_save_storage)
nx_test(platform/memguard_rule)
nx_test(platform/memory SOURCES runtime/src/platform/memory.cpp)
nx_test(platform/write_watch SOURCES runtime/src/platform/write_watch.cpp DEFS _CRT_SECURE_NO_WARNINGS)  # as the game: getenv
if(WIN32)
    nx_test(platform/memguard SOURCES runtime/src/platform/memguard_win.cpp LIBS psapi)
endif()
if(NX_X86_LEVEL STREQUAL "v3")  # the player leaves both to the SDK on a CPU without fma
    nx_test(platform/sincosf)
endif()
# Android's driver import (Java without Android's classes), where there is a JDK.
find_program(NX_JAVAC javac)
find_program(NX_JAVA java)
if(NX_JAVAC AND NX_JAVA)
    set(_driver_classes "${CMAKE_BINARY_DIR}/driver_file_classes")
    file(MAKE_DIRECTORY "${_driver_classes}")
    add_test(NAME driver_file_build COMMAND "${NX_JAVAC}" -encoding UTF-8 -nowarn -d "${_driver_classes}"
             "${CMAKE_SOURCE_DIR}/android/java/io/github/projecthorizons/DriverFile.java"
             "${CMAKE_CURRENT_LIST_DIR}/platform/DriverFileTest.java")
    add_test(NAME driver_file COMMAND "${NX_JAVA}" -cp "${_driver_classes}"
             io.github.projecthorizons.DriverFileTest "${CMAKE_BINARY_DIR}")
    set_tests_properties(driver_file_build PROPERTIES FIXTURES_SETUP driver_file_classes)
    set_tests_properties(driver_file PROPERTIES FIXTURES_REQUIRED driver_file_classes)
endif()

# ---- saves ----
nx_test(saves/save_profiles BY_HAND SOURCES runtime/src/saves/saves.cpp LIBS nx_save_storage)
foreach(_part RANGE 3)  # four parts, run at once with ctest -j: one alone takes ~40 s on Windows
    add_test(NAME save_profiles_${_part} COMMAND save_profiles_test ${_part} 4)
endforeach()
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    nx_test(saves/save_kill BY_HAND SOURCES runtime/src/saves/saves.cpp LIBS nx_save_storage ${CMAKE_DL_LIBS})
    set_target_properties(save_kill_test PROPERTIES ENABLE_EXPORTS ON)  # libstdc++ calls its rename() and so on
    # Four parts, run at once with ctest -j, with their saves in memory (tmpfs): it kills at the calls it counts
    # itself, and a kill isn't a power cut, so a disk's fsync only costs time. On GitHub's runners: 160-540 s on
    # disk, 50-120 s in memory, ~50 s in four parts.
    foreach(_part RANGE 3)
        add_test(NAME save_kill_${_part} COMMAND save_kill_test ${_part} 4)
        set_tests_properties(save_kill_${_part} PROPERTIES TIMEOUT 900 ENVIRONMENT TMPDIR=/dev/shm)
    endforeach()
endif()

# ---- ui, util ----
nx_test(ui/ui_text SOURCES runtime/src/ui/i18n.cpp)
nx_test(util/aes_blocks)
nx_link_clang_builtins(aes_blocks_test)
nx_test(util/json)
nx_test(util/run_process SOURCES runtime/src/util/run_process.cpp)

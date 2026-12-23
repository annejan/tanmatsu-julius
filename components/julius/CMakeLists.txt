# SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
# SPDX-License-Identifier: AGPL-3.0-only
#
# Julius, the open-source engine for Caesar III, as an ESP-IDF component.
#
# julius/ is the unchanged upstream (a git submodule). Everything of it
# builds except:
#  - src/platform/: the SDL layer. port/ has its functions.
#  - graphics/screenshot.c (libpng) and core/backtrace.c (execinfo.h).
#  - the five files that patch_engine.py copies with changes: four for
#    16-bit pixels (port/jl_pixel.h), core/smacker.c for memory.

set(JL_DIR ${CMAKE_CURRENT_LIST_DIR}/julius)
set(JL_SRC ${JL_DIR}/src)
set(JL_GEN ${CMAKE_CURRENT_BINARY_DIR}/generated)

if(NOT EXISTS ${JL_SRC}/game/game.c)
    message(FATAL_ERROR "components/julius/julius is empty: git submodule update --init")
endif()

file(GLOB_RECURSE engine_srcs ${JL_SRC}/*.c)
list(FILTER engine_srcs EXCLUDE REGEX "/src/platform/")
list(REMOVE_ITEM engine_srcs ${JL_SRC}/graphics/screenshot.c ${JL_SRC}/core/backtrace.c)

set(patched core/image.c core/smacker.c graphics/graphics.c graphics/image.c graphics/video.c)
set(patched_srcs)
foreach(rel ${patched})
    if(NOT EXISTS ${JL_SRC}/${rel})
        message(FATAL_ERROR "${rel} is gone upstream")
    endif()
    list(REMOVE_ITEM engine_srcs ${JL_SRC}/${rel})
    list(APPEND patched_srcs ${JL_GEN}/${rel})
endforeach()

set(port_srcs
    port/jl_autorun.c
    port/jl_files.c
    port/jl_game.c
    port/jl_input.c
    port/jl_sound.c
    port/jl_stubs.c
    port/jl_tanmatsu.c
)

idf_component_register(
    SRCS ${engine_srcs} ${patched_srcs} ${port_srcs}
    INCLUDE_DIRS port
    PRIV_INCLUDE_DIRS ${JL_SRC}
    PRIV_REQUIRES esp_timer esp_app_format esp_pm badge-bsp
                  tpk_display tpk_audio tpk_sdlog tpk_crashlog tpk_badge_hid tpk_profiler
    LDFRAGMENTS linker.lf
)

# ESP-IDF reads this file twice; the first pass must make nothing.
if(CMAKE_BUILD_EARLY_EXPANSION)
    return()
endif()

# The changed copies, made again when the table or upstream changes.
idf_build_get_property(python PYTHON)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
    ${CMAKE_CURRENT_LIST_DIR}/patch_engine.py)
foreach(rel ${patched})
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${JL_SRC}/${rel})
endforeach()
execute_process(
    COMMAND ${python} ${CMAKE_CURRENT_LIST_DIR}/patch_engine.py ${JL_SRC} ${JL_GEN}
    RESULT_VARIABLE patch_result
    OUTPUT_VARIABLE patch_output
)
if(NOT patch_result EQUAL 0)
    message(FATAL_ERROR "patch_engine.py failed")
endif()
# The table and this list must name the same files.
string(REPLACE "\n" ";" patch_output "${patch_output}")
list(REMOVE_ITEM patch_output "")
list(SORT patch_output)
if(NOT "${patch_output}" STREQUAL "${patched}")
    message(FATAL_ERROR "patch_engine.py made ${patch_output}, the build takes ${patched}")
endif()
foreach(rel ${patched})
    # A copy no longer finds the headers next to the original.
    get_filename_component(dir ${JL_SRC}/${rel} DIRECTORY)
    set_source_files_properties(${JL_GEN}/${rel} PROPERTIES COMPILE_OPTIONS
        "-iquote;${dir};-include;${CMAKE_CURRENT_LIST_DIR}/port/jl_pixel.h")
endforeach()

# Upstream builds as C99 with its own warnings on; here they are noise.
set_source_files_properties(${engine_srcs} ${patched_srcs} PROPERTIES COMPILE_FLAGS "-w -std=gnu99 -O2")

# The version that the main menu shows: upstream's CMake generates it.
execute_process(
    COMMAND git -C ${JL_DIR} rev-parse --short HEAD
    OUTPUT_VARIABLE jl_commit OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET
)
target_compile_definitions(${COMPONENT_LIB} PRIVATE "JULIUS_VERSION=\"1.8.0-${jl_commit} Tanmatsu\"")

if(JULIUS_RELEASE)
    target_compile_definitions(${COMPONENT_LIB} PRIVATE JULIUS_RELEASE=1)
endif()

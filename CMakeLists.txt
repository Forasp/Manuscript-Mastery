cmake_minimum_required(VERSION 3.20)
project(ManuscriptMastery C CXX)

# THE NATIVE TESTS OPTIMISED, THEIR ASSERTS KEPT (design ruling, 2026-12-10; mm_slice ran 172 min at -O0): the gate builds native as
# RelWithDebInfo (-O2 -g), and RelWithDebInfo here keeps assert() live -- no -DNDEBUG -- so every engine and game assert
# still fires as in Debug. (The web build's Release is untouched.)
foreach(_lang C CXX)
    string(REPLACE "-DNDEBUG" "" CMAKE_${_lang}_FLAGS_RELWITHDEBINFO "${CMAKE_${_lang}_FLAGS_RELWITHDEBINFO}")
    string(REPLACE "/DNDEBUG" "" CMAKE_${_lang}_FLAGS_RELWITHDEBINFO "${CMAKE_${_lang}_FLAGS_RELWITHDEBINFO}")
endforeach()

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# Manuscript Mastery is a Bliss game: the engine lives in the
# `bliss/` folder, and our code self-registers with it (bliss/game/game_registry.h).
# Every *.cpp under src/ is compiled into the engine's shell targets as a script.
set(BLISS_EXTRA_SCRIPT_DIRS "${CMAKE_CURRENT_SOURCE_DIR}/src" CACHE STRING
    "Manuscript Mastery game sources" FORCE)
# The HUD's icons (the director's library HUD; tools/render_hud_icons.js): staged into the web build's sprites/ like the engine's own
set(BLISS_EXTRA_SPRITE_DIRS "${CMAKE_CURRENT_SOURCE_DIR}/project/sprites" CACHE STRING
    "Manuscript Mastery sprites (the HUD's icons)" FORCE)

# Windows native builds (clang++ against the MSVC runtime): the CRT hides M_PI and
# friends unless asked for them. The engine's own CMake does all of this from engine
# branch mm/windows-native on; delete this block once the bliss pin includes it.
if(WIN32 AND NOT EMSCRIPTEN)
    add_compile_definitions(_USE_MATH_DEFINES _CRT_SECURE_NO_WARNINGS)
    # fp32.32 maths uses 128-bit integer division (__divti3 & co.), which lives in clang's
    # compiler-rt builtins, not in the MSVC runtime.
    if(CMAKE_CXX_COMPILER_ID STREQUAL "Clang")
        execute_process(COMMAND ${CMAKE_CXX_COMPILER} --rtlib=compiler-rt -print-libgcc-file-name
                        OUTPUT_VARIABLE BLISS_CLANG_BUILTINS OUTPUT_STRIP_TRAILING_WHITESPACE)
        if(EXISTS "${BLISS_CLANG_BUILTINS}")
            link_libraries("${BLISS_CLANG_BUILTINS}")
        else()
            message(WARNING "clang builtins not found (${BLISS_CLANG_BUILTINS}); native link may fail")
        endif()
    endif()
endif()

# World scale (src/mm_units.h is the switch). A build may override it to test the other scale:
#   cmake -DMM_UNITS_PER_METRE=10 ...    (re-author with the tools' --units 10 to match)
set(MM_UNITS_PER_METRE "" CACHE STRING "Override src/mm_units.h's units per metre (testing)")
if(MM_UNITS_PER_METRE)
    add_compile_definitions(MM_UNITS_PER_METRE=${MM_UNITS_PER_METRE})
endif()

# The public web build (docs/hosting.md): the developer keys are compiled out, so no browser pref
# (mm.dev=1) can turn them on. The deploy workflow sets it; local and test builds leave it off.
option(MM_PUBLIC_BUILD "A build for the public site: no developer mode" OFF)
if(MM_PUBLIC_BUILD)
    add_compile_definitions(MM_PUBLIC_BUILD=1)
endif()

# ---- game logic and data ---------------------------------------------------------------
# src/logic/ is the engine-agnostic half of the game (call numbers, conditions, puzzles,
# ledger, curses): compiled into the game AND into the native unit tests.
file(GLOB MM_LOGIC_SOURCES CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/logic/*.cpp")

# The data files (project/data/**/*.json) are carried into the build as bytes the game parses
# at boot (tools/embed_data.py). Editing a data file re-runs configure, which re-embeds.
# tools/dev-env.ps1 names the interpreter that has Pillow + PyYAML in $env:MM_PYTHON; it wins over
# whatever FindPython3 cached on an earlier configure (a stray python elsewhere on the machine
# once made the web build skip writing/ without failing).
if(DEFINED ENV{MM_PYTHON} AND EXISTS "$ENV{MM_PYTHON}")
  set(Python3_EXECUTABLE "$ENV{MM_PYTHON}" CACHE FILEPATH "Python for the data tools" FORCE)
endif()
find_package(Python3 REQUIRED COMPONENTS Interpreter)
set(MM_DATA_DIR "${CMAKE_CURRENT_SOURCE_DIR}/project/data")
file(GLOB_RECURSE MM_DATA_FILES CONFIGURE_DEPENDS "${MM_DATA_DIR}/*.json")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${MM_DATA_FILES}
             "${CMAKE_CURRENT_SOURCE_DIR}/tools/embed_data.py")
# The writing stream's books, facts and rooms (writing/, schema 2) are imported into the same
# format (tools/import_writing.py) and embedded after project/data. Skipped, with a warning, when
# writing/books is not in the tree yet or PyYAML is missing.
set(MM_WRITING_DATA_DIR "${CMAKE_CURRENT_BINARY_DIR}/generated/writing_data")
file(REMOVE_RECURSE "${MM_WRITING_DATA_DIR}")
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/writing/rooms.md" AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/writing/facts.yaml")
    file(GLOB_RECURSE MM_WRITING_FILES CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/writing/books/*.yaml")
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${MM_WRITING_FILES}
                 "${CMAKE_CURRENT_SOURCE_DIR}/writing/facts.yaml" "${CMAKE_CURRENT_SOURCE_DIR}/writing/rooms.md"
                 "${CMAKE_CURRENT_SOURCE_DIR}/writing/works/volumes.json"
                 "${CMAKE_CURRENT_SOURCE_DIR}/writing/look-texts.yaml"
                 "${CMAKE_CURRENT_SOURCE_DIR}/writing/panel-texts.yaml" "${CMAKE_CURRENT_SOURCE_DIR}/writing/teaching.yaml"
                 "${CMAKE_CURRENT_SOURCE_DIR}/writing/credits.txt"
                 "${CMAKE_CURRENT_SOURCE_DIR}/project/project.json"
                 "${CMAKE_CURRENT_SOURCE_DIR}/tools/import_writing.py")
    execute_process(COMMAND ${Python3_EXECUTABLE} "${CMAKE_CURRENT_SOURCE_DIR}/tools/import_writing.py"
                            --out "${MM_WRITING_DATA_DIR}"
                    RESULT_VARIABLE _mm_import OUTPUT_VARIABLE _mm_import_out ERROR_VARIABLE _mm_import_err)
    if(_mm_import EQUAL 0)
        message(STATUS "${_mm_import_out}")
    else()
        message(WARNING "writing data not imported: ${_mm_import_err}")
    endif()
endif()
set(MM_EMBED_CPP "${CMAKE_CURRENT_BINARY_DIR}/generated/mm_data_embed.cpp")
# THE WEB BUILD SHIPS ITS DATA BESIDE THE WASM (2026-12-14, the host's 25 MiB per-file cap: embedded,
# the 35 MB of data made bliss.wasm 37.4 MB). The same files, in the same order and under the same
# names as the embedded table ("1:" before the writing import's), go into the engine's DATA PACK
# (bliss/tools/data_pack.py, gzipped: 5.2 MB), copied beside bliss.js as game_data.bdp; the shell hands
# it over before bliss_init and the catalogue reads it (src/mm_components.cpp, catalog_boot). The web
# build's embedded table is then empty. Native builds (mm_slice, mm_tests' engine, the editor's
# native tools) keep the embedded table: they are unchanged.
if(EMSCRIPTEN)
    set(MM_DATA_PACK "${CMAKE_CURRENT_BINARY_DIR}/generated/game_data.bdp")
    execute_process(COMMAND ${Python3_EXECUTABLE} "${CMAKE_CURRENT_SOURCE_DIR}/bliss/tools/data_pack.py" --gzip
                            --out "${MM_DATA_PACK}" --dir "${MM_DATA_DIR}" --dir "1:@${MM_WRITING_DATA_DIR}" --ext .json
                    COMMAND_ERROR_IS_FATAL ANY)
    set(BLISS_DATA_PACK "${MM_DATA_PACK}" CACHE FILEPATH "A game's data pack (.bdp) shipped beside the wasm (web)" FORCE)
    execute_process(COMMAND ${Python3_EXECUTABLE} "${CMAKE_CURRENT_SOURCE_DIR}/tools/embed_data.py" "${MM_EMBED_CPP}"
                    COMMAND_ERROR_IS_FATAL ANY)
else()
    execute_process(COMMAND ${Python3_EXECUTABLE} "${CMAKE_CURRENT_SOURCE_DIR}/tools/embed_data.py"
                            "${MM_EMBED_CPP}" "${MM_DATA_DIR}" "${MM_WRITING_DATA_DIR}"
                    COMMAND_ERROR_IS_FATAL ANY)
endif()

# THE BUILD'S VERSION, on the title screen: the release tag a deploy passes (-DMM_VERSION=v1.2.3), else "dev" and the
# commit. Its own small file, made again at every build and left alone when nothing changed (tools/version.cmake)
set(MM_VERSION "" CACHE STRING "The release tag this build is (v1.2.3); empty: a development build")
set(MM_VERSION_CPP "${CMAKE_CURRENT_BINARY_DIR}/generated/mm_version.cpp")
set(_mm_version_cmd ${CMAKE_COMMAND} "-DOUT=${MM_VERSION_CPP}" "-DSRC=${CMAKE_CURRENT_SOURCE_DIR}" "-DVERSION=${MM_VERSION}"
    -P "${CMAKE_CURRENT_SOURCE_DIR}/tools/version.cmake")
execute_process(COMMAND ${_mm_version_cmd} COMMAND_ERROR_IS_FATAL ANY)
add_custom_target(mm_version COMMAND ${_mm_version_cmd} BYPRODUCTS "${MM_VERSION_CPP}" VERBATIM)

set(BLISS_EXTRA_GAME_SOURCES "${MM_LOGIC_SOURCES};${MM_EMBED_CPP};${MM_VERSION_CPP}" CACHE STRING
    "Manuscript Mastery non-script game sources" FORCE)
# Our components' SERIALIZED members (src/serial.json -> generated tables).
set(BLISS_EXTRA_SERIAL_SPECS "${CMAKE_CURRENT_SOURCE_DIR}/src/serial.json" CACHE STRING
    "Manuscript Mastery serialization specs" FORCE)

# Drop-in multiplayer: when the engine declares sessions (world_net_* and the peer hook, engine
# branch mm/mp-latejoin), src/mm_peers.cpp spawns and removes simulacra from the hook.
file(READ "${CMAKE_CURRENT_SOURCE_DIR}/bliss/game/game_registry.h" _mm_registry)
string(FIND "${_mm_registry}" "game_register_peer_hook" _mm_peer_hook)
if(_mm_peer_hook GREATER -1)
    add_compile_definitions(MM_HAVE_NET=1)
    message(STATUS "Manuscript Mastery: engine has drop-in sessions (peer hook) - simulacra follow the roster")
endif()

# Pointer-lock mouse-look (engine branch mm/pointer-lock) and paginated rich text for books
# (mm/rich-text): src/mm_look.cpp and src/mm_hud.cpp use them when the engine declares them.
file(READ "${CMAKE_CURRENT_SOURCE_DIR}/bliss/game/world_api.h" _mm_world_api)
string(FIND "${_mm_world_api}" "world_pointer_lock(" _mm_lock)
if(_mm_lock GREATER -1)
    add_compile_definitions(MM_HAVE_POINTER_LOCK=1)
    message(STATUS "Manuscript Mastery: engine has pointer lock - mouse-look through LookX/LookY")
endif()
string(FIND "${_mm_world_api}" "world_atmosphere_set(" _mm_atmo)
if(_mm_atmo GREATER -1)
    add_compile_definitions(MM_HAVE_ATMOSPHERE=1)
    message(STATUS "Manuscript Mastery: engine has atmosphere - the scene follows the season clock, particles for curses and spells")
endif()
string(FIND "${_mm_world_api}" "world_region_of(" _mm_regions)
if(_mm_regions GREATER -1)
    add_compile_definitions(MM_HAVE_REGIONS=1)
    message(STATUS "Manuscript Mastery: engine has regions - dormant rooms sleep in the engine, portals teleport")
endif()
string(FIND "${_mm_world_api}" "world_ui_rich_page_count" _mm_rich)
if(_mm_rich GREATER -1)
    add_compile_definitions(MM_HAVE_RICH_TEXT=1)
    message(STATUS "Manuscript Mastery: engine has rich text - the reader paginates")
endif()
# A floor on drawn text that is not saved (engine PR 219): on a small screen the game keeps every word at 15 px or more
# (src/mm_play_moments.cpp), never touching the player's own readable-text setting
string(FIND "${_mm_world_api}" "world_ui_set_min_text_floor(" _mm_floor)
if(_mm_floor GREATER -1)
    add_compile_definitions(MM_HAVE_TEXT_FLOOR=1)
endif()
# Inline icons in rich text (engine mm/rich-icon, round 19: <icon=NAME scale= tint=>): the Commonplace Book's note, lore
# and lead lines wear art's icons (src/mm_hud.cpp). Without it the tag would print as text, so it is left out.
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/bliss/engine/ui/rich_text.h")
    file(READ "${CMAKE_CURRENT_SOURCE_DIR}/bliss/engine/ui/rich_text.h" _mm_rich_h)
    string(FIND "${_mm_rich_h}" "RICH_FRAG_ICON" _mm_rich_icon)
    if(_mm_rich_icon GREATER -1)
        add_compile_definitions(MM_HAVE_RICH_ICON=1)
        message(STATUS "Manuscript Mastery: engine has inline rich-text icons - the journal's lines wear them")
    endif()
endif()

# The public web build (MM_PUBLIC_BUILD, set by the deploy) ships the engine's public runtime too: the
# exports that write game state from the page are left out of it (bliss/CMakeLists.txt BLISS_PUBLIC,
# bliss/docs/shipping.md > The public build).
if(MM_PUBLIC_BUILD)
    set(BLISS_PUBLIC ON CACHE BOOL "Also build the public runtime (public/)" FORCE)
endif()
add_subdirectory(bliss)

# ---- native tests ------------------------------------------------------------------------
if(NOT EMSCRIPTEN)
    enable_testing()
    # Pure logic: no engine.
    add_executable(mm_tests tests/test_logic.cpp tests/test_audio.cpp tests/test_narration.cpp tests/test_notes.cpp ${MM_LOGIC_SOURCES})
    target_include_directories(mm_tests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
    target_compile_definitions(mm_tests PRIVATE MM_DATA_DIR="${MM_DATA_DIR}" MM_WRITING_DATA_DIR="${MM_WRITING_DATA_DIR}")
    target_compile_options(mm_tests PRIVATE -fno-exceptions -fno-rtti -Wall -Wextra)
    add_test(NAME mm_logic COMMAND mm_tests)

    # The game in the engine, headless: the authored graybox scene, played through game
    # commands, saved and loaded back (tests/test_world.cpp).
    add_executable(mm_world tests/test_world.cpp ${BLISS_SHELL_SOURCES})
    target_compile_definitions(mm_world PRIVATE BLISS_NO_SMOKE_MAIN
        MM_PROJECT_DIR="${CMAKE_CURRENT_SOURCE_DIR}/project")
    target_include_directories(mm_world PRIVATE "${BLISS_SERIAL_DIR}" "${CMAKE_CURRENT_SOURCE_DIR}/src"
                               "${CMAKE_CURRENT_SOURCE_DIR}/bliss")
    target_link_libraries(mm_world bliss_engine)
    add_dependencies(mm_world bliss_serial_tables)
    add_test(NAME mm_world COMMAND mm_world)

    # The vertical slice, headless: rooms 1-3 from the kit and writing, played through game
    # commands under the project's settings (tests/test_slice.cpp; tools/author_slice.py).
    add_executable(mm_slice tests/test_slice.cpp ${BLISS_SHELL_SOURCES})
    target_compile_definitions(mm_slice PRIVATE BLISS_NO_SMOKE_MAIN
        MM_PROJECT_DIR="${CMAKE_CURRENT_SOURCE_DIR}/project")
    target_include_directories(mm_slice PRIVATE "${BLISS_SERIAL_DIR}" "${CMAKE_CURRENT_SOURCE_DIR}/src"
                               "${CMAKE_CURRENT_SOURCE_DIR}/bliss")
    target_link_libraries(mm_slice bliss_engine)
    add_dependencies(mm_slice bliss_serial_tables)
    add_test(NAME mm_slice COMMAND mm_slice)
    # CAN THE GAME BE FINISHED? A headless playthrough bot over the slice scene: a New Game on Normal driven to the
    # Turning and NG+ by game commands alone, goal-directed over the data's conditions (tests/completability.cpp).
    # Long: not a ctest; tools/bot-tests.ps1 runs it in chunks.
    add_executable(mm_complete tests/completability.cpp ${BLISS_SHELL_SOURCES})
    target_compile_definitions(mm_complete PRIVATE BLISS_NO_SMOKE_MAIN
        MM_PROJECT_DIR="${CMAKE_CURRENT_SOURCE_DIR}/project")
    target_include_directories(mm_complete PRIVATE "${BLISS_SERIAL_DIR}" "${CMAKE_CURRENT_SOURCE_DIR}/src"
                               "${CMAKE_CURRENT_SOURCE_DIR}/bliss")
    target_link_libraries(mm_complete bliss_engine)
    add_dependencies(mm_complete bliss_serial_tables)
    # THE MODEL THE GAME DRAWS IS THE ONE THE ROOMS WERE LAID OUT FOR: each tiled model has its plain one's sockets, and no book
    # in a slot of its own is cut by its furniture's dividers (the Register Case was drawn in an older design): exit 1 naming them
    add_test(NAME mm_tiled_models COMMAND ${Python3_EXECUTABLE} "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_tiled_models.py")
    # THINGS STAND ON WHAT HOLDS THEM: a shelved book wholly on its shelf, every lamp, prop and loose thing resting on
    # something (the desk lamp hung in the air), and each piece drawn with all its parts: exit 1 naming them
    add_test(NAME mm_things_stand COMMAND ${Python3_EXECUTABLE} "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_things_stand.py")
    # A SCENE BUILD MOVES NO LOOSE THING WHOSE SPOT IS STILL FREE (tools/floor_places.py), and says how many it moved: exit 1
    add_test(NAME mm_floor_places COMMAND ${Python3_EXECUTABLE} "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_floor_places.py")
    add_test(NAME mm_no_test_hooks COMMAND ${Python3_EXECUTABLE} "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_no_test_hooks.py")
    # THE ANONYMOUS PLAY COUNTS' ENDPOINT (deploy/web/api.js) drops a bad batch, and the deploy guard allows it and nothing more
    add_test(NAME mm_metrics_api COMMAND ${Python3_EXECUTABLE} "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_metrics_api.py")
    # NO OVERLAPPING CASES OR FURNITURE in art's layouts (the playtest 2026-11-27b #3): exit code = pairs
    add_test(NAME mm_layout_overlaps COMMAND ${Python3_EXECUTABLE} "${CMAKE_CURRENT_SOURCE_DIR}/tools/check_overlaps.py")
    # EVERY BOOK'S MESH AGREES WITH ITS DATA AND THE BOOK CONVENTION (the playtest 2026-11-27c: "some books are authored
    # in the wrong dimensions"; the case boxes stood sideways): exit 1 on any disagreement
    add_test(NAME mm_book_dims COMMAND ${Python3_EXECUTABLE} "${CMAKE_CURRENT_SOURCE_DIR}/tools/check_book_dims.py"
             --writing "${CMAKE_CURRENT_BINARY_DIR}/generated/writing_data")
    # EVERY COMMITTED MESH IS WHAT ITS GLB COMPILES TO (the lead, round 43: the hands and SM_Orrery-1 were days stale behind
    # their glbs): exit 1 naming the stale meshes; pieces unchanged since they passed are skipped (build/bmesh-fresh-cache.json)
    add_test(NAME mm_bmesh_fresh COMMAND ${Python3_EXECUTABLE} "${CMAKE_CURRENT_SOURCE_DIR}/tools/check_bmesh_fresh.py")
    # NO WALL SHOWS BEHIND A BOOKCASE'S SHELVES: every case's back is closed to its frame (tools/case_backs.py): exit 1 naming
    # the open ones
    add_test(NAME mm_case_backs COMMAND ${Python3_EXECUTABLE} "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_case_backs.py")
endif()

# (every program with the game in it waits for the version's file)
foreach(_t bliss bliss_smoke mm_world mm_slice)
    if(TARGET ${_t})
        add_dependencies(${_t} mm_version)
    endif()
endforeach()

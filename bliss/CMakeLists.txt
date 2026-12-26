cmake_minimum_required(VERSION 3.20)
project(bliss CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# Engine discipline: no exceptions, no RTTI (architecture doc Â§4).
add_compile_options(-fno-exceptions -fno-rtti -Wall -Wextra)

# WINDOWS NATIVE (clang++ against the MSVC runtime — the clang that ships with Visual Studio;
# MSVC's own cl does not take the GCC-style flags above). Two things the MSVC runtime does not
# give a POSIX-minded codebase:
#   - M_PI and friends, which <cmath> hides unless _USE_MATH_DEFINES is defined first;
#   - 128-bit integer division (__divti3, __udivti3, __modti3), which fp32.32 maths emits for
#     its i128 intermediates. Those live in clang's compiler-rt builtins, not in the MSVC CRT,
#     so the builtins archive is linked into every target. clang reports where it is.
# A game that carries Bliss as a submodule gets both through add_subdirectory(): the compile
# definition and the link go to every target in this directory, and the parent can read
# BLISS_WIN_BUILTINS for targets of its own.
if(WIN32 AND NOT EMSCRIPTEN)
    # _CRT_SECURE_NO_WARNINGS: the CRT deprecates strncpy/getenv in favour of its _s variants,
    # which exist nowhere else; the portable calls stay.
    add_compile_definitions(_USE_MATH_DEFINES _CRT_SECURE_NO_WARNINGS)
    if(CMAKE_CXX_COMPILER_ID STREQUAL "Clang")
        execute_process(COMMAND ${CMAKE_CXX_COMPILER} --rtlib=compiler-rt -print-libgcc-file-name
                        OUTPUT_VARIABLE BLISS_WIN_BUILTINS OUTPUT_STRIP_TRAILING_WHITESPACE
                        ERROR_QUIET)
        if(BLISS_WIN_BUILTINS AND EXISTS "${BLISS_WIN_BUILTINS}")
            link_libraries("${BLISS_WIN_BUILTINS}")
            message(STATUS "Bliss: linking clang builtins ${BLISS_WIN_BUILTINS}")
        else()
            message(FATAL_ERROR "Bliss: clang's compiler-rt builtins were not found "
                "('${BLISS_WIN_BUILTINS}'). Install the 'C++ Clang tools for Windows' component "
                "of Visual Studio; fp32.32 maths needs its 128-bit division.")
        endif()
        if(NOT CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
            set(BLISS_WIN_BUILTINS "${BLISS_WIN_BUILTINS}" PARENT_SCOPE)
        endif()
    elseif(MSVC)
        message(FATAL_ERROR "Bliss: MSVC's cl is not supported (GCC-style flags, __int128). "
            "Build natively with the clang++ that ships with Visual Studio: "
            "-DCMAKE_CXX_COMPILER=clang++ (with the 'C++ Clang tools' component installed).")
    endif()
endif()

# THE SHIPPING BUILD (2026-11-28; docs/shipping.md ▸ The release build): Release plus BLISS_SHIP=ON,
# for the web. On top of Release (BLISS_RELEASE: asserts compiled out; -sASSERTIONS=0):
#   - BLISS_SHIP_OPT, the optimiser for compile AND link (wasm-opt): -O3 (default; the faster
#     frame, measured) or -Oz (the smaller wasm);
#   - link-time optimisation (-flto) across the engine and the game compiled in;
#   - source maps made (-gsource-map) and moved out of the shipped directory, the shell's JS and
#     game.html's scripts minified (tools/ship_finish.js, maps beside them in <build>/maps).
# The dev server's build is Release without it. Both simulate bit for bit alike
# (tests/build_determinism.js) and carry the same build ID (tools/build_id.py), so they co-op.
option(BLISS_SHIP "Shipping web build: LTO, BLISS_SHIP_OPT, separate source maps, minified shell" OFF)
set(BLISS_SHIP_OPT "-O3" CACHE STRING "The shipping build's optimiser (-O3 or -Oz)")
if(CMAKE_BUILD_TYPE STREQUAL "Release")
    add_compile_definitions(BLISS_RELEASE)
    if(BLISS_SHIP AND EMSCRIPTEN)
        set(CMAKE_CXX_FLAGS_RELEASE "-DNDEBUG")          # the optimiser is BLISS_SHIP_OPT's alone
        # line tables in the objects feed the source map only (the shipped wasm carries none)
        add_compile_options(${BLISS_SHIP_OPT} -flto -gline-tables-only)
    else()
        add_compile_options(-O3)
    endif()
else()
    add_compile_options(-O1 -g)
endif()

set(BLISS_ENGINE_SOURCES
    engine/core/heap.cpp
    engine/core/engine.cpp
    engine/core/datatable.cpp
    engine/core/lz.cpp
    engine/core/delta.cpp
    engine/core/save_file.cpp
    engine/core/data_pack.cpp
    engine/scene/components.cpp
    engine/sim/collision.cpp
    engine/sim/rigid.cpp
    engine/scene/raycast.cpp
    engine/core/prof.cpp
    engine/events/event_bus.cpp
    engine/input/input.cpp
    engine/net/lockstep.cpp
    engine/ui/ui.cpp
    engine/ui/ui_nav.cpp
    engine/ui/rich_text.cpp
    engine/ui/text_area.cpp
)

# How many component types this BUILD can register. Every game compiled in
# registers its types at boot (the engine's own plus a game's fit 64); a
# game in its own repository that compiles more in raises it from its own
# CMakeLists before add_subdirectory(engine). Per-PROJECT pool sizes are not
# here: they are project.json "caps", applied at boot (bliss_set_cap).
set(BLISS_MAX_COMPONENT_TYPES 64 CACHE STRING
    "Component types a build can register (all games compiled in)")
add_compile_definitions(BLISS_MAX_COMPONENT_TYPES=${BLISS_MAX_COMPONENT_TYPES})

add_library(bliss_engine STATIC ${BLISS_ENGINE_SOURCES})
target_include_directories(bliss_engine PUBLIC engine)
target_compile_definitions(bliss_engine PUBLIC BLISS_MAX_COMPONENT_TYPES=${BLISS_MAX_COMPONENT_TYPES})

# The game-facing layer (game/): world_api, the project's input actions, the player layer
# (input, the view, frame ownership, the viewer), the registry games add themselves to, and the
# presentation types the renderers read. Compiled into the shell targets. No game lives here.
# game/scripts/ is where the editor drops a user's script components (Assets ▸ a .cpp, then
# Rebuild Engine); the engine ships it empty and git ignores what lands there.
file(GLOB BLISS_SCRIPT_SOURCES CONFIGURE_DEPENDS game/scripts/*.cpp)
# THE E2E FIXTURE GAME (tests/fixtures/game): test scaffolding the browser suites need — a
# mover driven by game commands, numbers to edit, an entity field, buttons that change the
# scene. OFF by default so no shipped build carries it; the e2e build turns it on. The shell's own
# test exports (bliss_test_*, shell/scale_world.inc) come with it, in the full runtime only.
option(BLISS_TEST_FIXTURES "Compile the e2e suites' fixture game (tests/fixtures/game) in" OFF)
if(BLISS_TEST_FIXTURES)
    file(GLOB _fixture_game CONFIGURE_DEPENDS tests/fixtures/game/*.cpp)
    list(APPEND BLISS_SCRIPT_SOURCES ${_fixture_game})
endif()

# A GAME MAY LIVE IN ITS OWN REPOSITORY. Such a game carries Bliss as
# a submodule and add_subdirectory()s this file, passing its own script and
# game directories here. Scripts in those directories self-register
# (game/game_registry.h); nothing in the engine knows which repo a component came
# from. Semicolon-separated lists of directories (scripts: every *.cpp in the
# directory) and of explicit source files (game code that is not a script).
set(BLISS_EXTRA_SCRIPT_DIRS "" CACHE STRING
    "Extra directories whose *.cpp are compiled in as self-registering scripts")
set(BLISS_EXTRA_GAME_SOURCES "" CACHE STRING
    "Extra game source files compiled into the shell targets")
set(BLISS_EXTRA_SPRITE_DIRS "" CACHE STRING
    "Extra sprite directories staged beside the web build (sprites/)")
foreach(dir IN LISTS BLISS_EXTRA_SCRIPT_DIRS)
    file(GLOB _extra CONFIGURE_DEPENDS "${dir}/*.cpp")
    list(APPEND BLISS_SCRIPT_SOURCES ${_extra})
endforeach()
list(APPEND BLISS_SCRIPT_SOURCES ${BLISS_EXTRA_GAME_SOURCES})

# SERIALIZATION TABLES (engine/scene/serialize.h): generated AT BUILD TIME from the component
# state structs and their SERIALIZED markers (tools/gen_serial_tables.py), so they can never go
# stale. The engine's own (shell/serial.json) is an .inc main.cpp includes; a game in its own
# repository adds a spec of its own to BLISS_EXTRA_SERIAL_SPECS and gets a .cpp compiled in.
set(BLISS_EXTRA_SERIAL_SPECS "" CACHE STRING
    "Extra serialization-table specs (JSON, engine/tools/gen_serial_tables.py) generated and compiled in")
find_package(Python3 REQUIRED COMPONENTS Interpreter)
set(BLISS_SERIAL_DIR "${CMAKE_CURRENT_BINARY_DIR}/serial")
set(BLISS_SERIAL_OUTPUTS "")
set(BLISS_SERIAL_GAME_SOURCES "")
foreach(spec IN ITEMS "${CMAKE_CURRENT_SOURCE_DIR}/shell/serial.json" ${BLISS_EXTRA_SERIAL_SPECS})
    get_filename_component(spec "${spec}" ABSOLUTE)
    file(READ "${spec}" _spec_json)
    string(JSON _out GET "${_spec_json}" out)
    execute_process(COMMAND ${Python3_EXECUTABLE} "${CMAKE_CURRENT_SOURCE_DIR}/tools/gen_serial_tables.py"
                    --spec "${spec}" --outdir "${BLISS_SERIAL_DIR}" --deps
                    OUTPUT_VARIABLE _deps OUTPUT_STRIP_TRAILING_WHITESPACE COMMAND_ERROR_IS_FATAL ANY)
    # a new source file matching the spec's globs re-runs this configure step
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${spec}")
    add_custom_command(OUTPUT "${BLISS_SERIAL_DIR}/${_out}"
        COMMAND ${Python3_EXECUTABLE} "${CMAKE_CURRENT_SOURCE_DIR}/tools/gen_serial_tables.py"
                --spec "${spec}" --outdir "${BLISS_SERIAL_DIR}"
        DEPENDS "${spec}" "${CMAKE_CURRENT_SOURCE_DIR}/tools/gen_serial_tables.py" ${_deps}
        COMMENT "serialization tables: ${_out}" VERBATIM)
    list(APPEND BLISS_SERIAL_OUTPUTS "${BLISS_SERIAL_DIR}/${_out}")
    if(_out MATCHES "\\.cpp$")
        list(APPEND BLISS_SERIAL_GAME_SOURCES "${BLISS_SERIAL_DIR}/${_out}")
    endif()
endforeach()
add_custom_target(bliss_serial_tables DEPENDS ${BLISS_SERIAL_OUTPUTS})
if(NOT CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    set(BLISS_SERIAL_DIR "${BLISS_SERIAL_DIR}" PARENT_SCOPE)
endif()

set(BLISS_GAME_SOURCES
    game/game_actions.cpp
    game/game_registry.cpp
    game/game_env.cpp
    game/player.cpp
    ${BLISS_SCRIPT_SOURCES}
    ${BLISS_SERIAL_GAME_SOURCES}
)

option(BLISS_SINGLE_FILE "Inline the .wasm into bliss.js (self-contained single-file builds)" OFF)

# A parent project (a game in its own repo) may build its own native harness
# out of the shell + game sources, with BLISS_NO_SMOKE_MAIN defined so the
# smoke's main() stays out of it.
set(BLISS_SHELL_SOURCES "")
foreach(src IN ITEMS shell/main.cpp ${BLISS_GAME_SOURCES})
    get_filename_component(_abs "${src}" ABSOLUTE BASE_DIR "${CMAKE_CURRENT_SOURCE_DIR}")
    list(APPEND BLISS_SHELL_SOURCES "${_abs}")
endforeach()
if(NOT CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    set(BLISS_SHELL_SOURCES "${BLISS_SHELL_SOURCES}" PARENT_SCOPE)
endif()

# An out-of-tree game's sprites are staged the same way the shared library's
# are, so SpriteRenderer names resolve identically on the dev server.
set(BLISS_EXTRA_SPRITE_COMMANDS "")
foreach(dir IN LISTS BLISS_EXTRA_SPRITE_DIRS)
    list(APPEND BLISS_EXTRA_SPRITE_COMMANDS
         COMMAND ${CMAKE_COMMAND} -E copy_directory ${dir} $<TARGET_FILE_DIR:bliss>/sprites)
endforeach()

if(EMSCRIPTEN)
    # --- WASM shell -----------------------------------------------------------
    set(BLISS_DATA_PACK "" CACHE FILEPATH "A game's data pack (.bdp) shipped beside the wasm (web)")
    # THE PUBLIC RUNTIME (2026-12-14; docs/shipping.md > The public build): BLISS_PUBLIC builds a
    # second engine, bliss_public (public/bliss.js + .wasm), from the same sources with BLISS_PUBLIC
    # defined, so the exports that write state from the page (BLISS_DEV_EXPORT in shell/main.cpp:
    # component fields, game commands, the sim's pause, scene building, selection) are not in it.
    # `bliss` keeps them: the node tools (publish, the scene compiler) boot it. The static export
    # ships public/'s runtime when it is there (tools/export_static.js).
    option(BLISS_PUBLIC "Also build the public runtime (public/): no state-writing exports" OFF)
    function(bliss_web_target tgt)
        add_executable(${tgt} shell/main.cpp ${BLISS_GAME_SOURCES})
        target_link_libraries(${tgt} bliss_engine)
        target_include_directories(${tgt} PRIVATE "${BLISS_SERIAL_DIR}")
        if(BLISS_TEST_FIXTURES AND NOT tgt STREQUAL "bliss_public")
            target_compile_definitions(${tgt} PRIVATE BLISS_TEST_FIXTURES=1)
        endif()
        add_dependencies(${tgt} bliss_serial_tables)
        set_target_properties(${tgt} PROPERTIES OUTPUT_NAME "bliss" SUFFIX ".js")
        target_link_options(${tgt} PRIVATE
            # THE 2 GB HARD CAP (Â§3.1). Keeping MAXIMUM_MEMORY at exactly 2 GB keeps
            # every pointer below 2^31 â†’ faster pointer code, and growth halts at
            # the cap. Do not raise this: it is an optimization, not just a limit.
            "-sINITIAL_MEMORY=128MB"
            "-sALLOW_MEMORY_GROWTH=1"
            "-sMAXIMUM_MEMORY=2GB"
            # web,node: the same bliss.js powers the browser editor AND the
            # headless node scene compiler (tools/scene_compiler.js).
            "-sENVIRONMENT=web,node"
            # HEAP* are typed views the JS side reads directly (scene_compiler.js
            # pulls the .bsb out of HEAPU8; the shells read vertex/matrix data out
            # of HEAPF32/HEAP32). Emscripten stopped attaching them to Module by
            # default, so they must be named here or they arrive undefined.
            "-sEXPORTED_RUNTIME_METHODS=UTF8ToString,ccall,HEAPU8,HEAP32,HEAPF32"
            "-sALLOW_TABLE_GROWTH=0"
            "-sASSERTIONS=0"
        )
        if(BLISS_SINGLE_FILE)
            target_link_options(${tgt} PRIVATE "-sSINGLE_FILE=1")
        endif()
        if(BLISS_SHIP AND CMAKE_BUILD_TYPE STREQUAL "Release")
            # the link optimises too (wasm-opt at BLISS_SHIP_OPT), across the whole program (LTO);
            # the source map is made beside the wasm and moved out by ship_finish.js
            target_link_options(${tgt} PRIVATE ${BLISS_SHIP_OPT} -flto "-gsource-map")
        endif()
        # THE DATA PACK (docs/shipping.md ▸ The data pack): a game that ships its data files beside
        # the wasm names the .bdp it wrote (tools/data_pack.py) in BLISS_DATA_PACK. It is copied beside
        # bliss.js as game_data.bdp, and the build says it expects one (bliss_data_pack_expected), so
        # the shell fetches it before bliss_init, and only when there is one.
        if(BLISS_DATA_PACK)
            if(NOT EXISTS "${BLISS_DATA_PACK}")
                message(FATAL_ERROR "Bliss: BLISS_DATA_PACK names ${BLISS_DATA_PACK}, which does not exist")
            endif()
            target_compile_definitions(${tgt} PRIVATE BLISS_HAS_DATA_PACK=1)
            # ...and bliss.js starts fetching it as it runs, alongside the wasm (shell/data_pack_pre.js)
            target_link_options(${tgt} PRIVATE "--pre-js=${CMAKE_CURRENT_SOURCE_DIR}/shell/data_pack_pre.js")
            set_property(TARGET ${tgt} APPEND PROPERTY LINK_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/shell/data_pack_pre.js")
        endif()
    endfunction()
    bliss_web_target(bliss)
    if(BLISS_DATA_PACK)
        # (bliss.js is written to this directory: the target sets no output directory of its own)
        add_custom_command(OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/game_data.bdp"
            COMMAND ${CMAKE_COMMAND} -E copy_if_different "${BLISS_DATA_PACK}" "${CMAKE_CURRENT_BINARY_DIR}/game_data.bdp"
            DEPENDS "${BLISS_DATA_PACK}" COMMENT "the data pack beside bliss.js")
        add_custom_target(bliss_data_pack ALL DEPENDS "${CMAKE_CURRENT_BINARY_DIR}/game_data.bdp")
    endif()
    if(BLISS_PUBLIC)
        bliss_web_target(bliss_public)
        target_compile_definitions(bliss_public PRIVATE BLISS_PUBLIC=1)
        set_target_properties(bliss_public PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/public")
        # ...and it is checked: none of the dropped exports may be in its wasm
        add_custom_command(TARGET bliss_public POST_BUILD
            COMMAND ${CMAKE_CROSSCOMPILING_EMULATOR} "${CMAKE_CURRENT_SOURCE_DIR}/tools/check_public_exports.js" "$<TARGET_FILE_DIR:bliss_public>/bliss.wasm"
            COMMENT "the public runtime has no state-writing exports")
    endif()
    # THE BUILD ID: a hash of the source (tools/build_id.py), beside bliss.js; every build
    # (an unchanged tree rewrites nothing)
    set(_bid_list "${CMAKE_CURRENT_BINARY_DIR}/build_id_inputs.txt")
    set(_bid_text "")
    if(BLISS_DATA_PACK)
        string(APPEND _bid_text "${BLISS_DATA_PACK}\n")    # the data is source too: it changes the id
    endif()
    foreach(src IN LISTS BLISS_GAME_SOURCES)
        get_filename_component(_abs "${src}" ABSOLUTE BASE_DIR "${CMAKE_CURRENT_SOURCE_DIR}")
        string(APPEND _bid_text "${_abs}\n")
    endforeach()
    file(WRITE "${_bid_list}" "${_bid_text}")
    find_package(Python3 COMPONENTS Interpreter QUIET)
    if(Python3_EXECUTABLE)
        add_custom_target(bliss_build_id ALL
            COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tools/build_id.py"
                    --out "$<TARGET_FILE_DIR:bliss>/bliss_build_id.txt"
                    --root "${CMAKE_CURRENT_SOURCE_DIR}" --extra-list "${_bid_list}"
                    --binary-dir "${CMAKE_BINARY_DIR}"
            DEPENDS bliss
            COMMENT "build id (a hash of the source)")
    endif()
    # NOTE: the game's scenes are NOT copied here. They live in a project
    # (projects/<name>/scenes/*.bscene) and reach the game through an explicit
    # publish step â€” `node tools/publish_project.js` or the editor's Publish
    # action â€” so what the game plays is always what a designer last saved.
    # Ship the static shell pages next to the build output. A custom ALL
    # target (not POST_BUILD) so html-only edits reach the server without a
    # relink; copy_if_different keeps it free when nothing changed.
    add_custom_target(bliss_pages ALL
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
                ${CMAKE_CURRENT_SOURCE_DIR}/shell/index.html
                $<TARGET_FILE_DIR:bliss>/index.html
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
                ${CMAKE_CURRENT_SOURCE_DIR}/shell/editor.html
                $<TARGET_FILE_DIR:bliss>/editor.html
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
                ${CMAKE_CURRENT_SOURCE_DIR}/shell/game.html
                $<TARGET_FILE_DIR:bliss>/game.html
        # the browser gate (a shipped game's front door; tools/export_static.js, docs/shipping.md)
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
                ${CMAKE_CURRENT_SOURCE_DIR}/shell/gate.html
                $<TARGET_FILE_DIR:bliss>/gate.html
        # the ONE op protocol: the editor loads the same executor the
        # headless tools require (tools/scene_ops.js) â€” no second copy
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
                ${CMAKE_CURRENT_SOURCE_DIR}/tools/scene_ops.js
                $<TARGET_FILE_DIR:bliss>/scene_ops.js
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
                ${CMAKE_CURRENT_SOURCE_DIR}/shell/photon_adapter.js
                $<TARGET_FILE_DIR:bliss>/photon_adapter.js
        # a static bundle's fetch answerer (tools/export_static.js ships the build's copy)
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
                ${CMAKE_CURRENT_SOURCE_DIR}/shell/static_fetch.js
                $<TARGET_FILE_DIR:bliss>/static_fetch.js
        # drop-in lockstep sessions (the transport half), shared by both shells
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
                ${CMAKE_CURRENT_SOURCE_DIR}/shell/bliss_net.js
                $<TARGET_FILE_DIR:bliss>/bliss_net.js
        # audio (the browser half), shared by both shells
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
                ${CMAKE_CURRENT_SOURCE_DIR}/shell/bliss_audio.js
                $<TARGET_FILE_DIR:bliss>/bliss_audio.js
        # every network request through one pool of 64 slots, shared by both shells
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
                ${CMAKE_CURRENT_SOURCE_DIR}/shell/bliss_downloads.js
                $<TARGET_FILE_DIR:bliss>/bliss_downloads.js
        # the player page's diagnostics: messages, copy details, retrying fetch (docs/shipping.md)
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
                ${CMAKE_CURRENT_SOURCE_DIR}/shell/bliss_diag.js
                $<TARGET_FILE_DIR:bliss>/bliss_diag.js
        # the WebGPU render backend, shared by both shells
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
                ${CMAKE_CURRENT_SOURCE_DIR}/shell/rhi_webgpu.js
                $<TARGET_FILE_DIR:bliss>/rhi_webgpu.js
        # ...and the advanced lighting model it hands off to (project.json "lighting_model")
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
                ${CMAKE_CURRENT_SOURCE_DIR}/shell/rhi_lighting.js
                $<TARGET_FILE_DIR:bliss>/rhi_lighting.js
        COMMAND ${CMAKE_COMMAND} -E copy_directory
                ${CMAKE_CURRENT_SOURCE_DIR}/docs/site
                $<TARGET_FILE_DIR:bliss>/docs
        # Sprite assets: SpriteRenderer names one of these, the shells fetch it
        # by name. Static files, not an /api/ route, so a built page and the dev
        # server resolve them identically.
        COMMAND ${CMAKE_COMMAND} -E copy_directory
                ${CMAKE_CURRENT_SOURCE_DIR}/assets/sprites
                $<TARGET_FILE_DIR:bliss>/sprites
        # Audio clips: AudioSource names one of these, the shell fetches it by
        # name. Same reasoning as sprites — static files, so the dev server and
        # a published page resolve them identically.
        COMMAND ${CMAKE_COMMAND} -E copy_directory
                ${CMAKE_CURRENT_SOURCE_DIR}/assets/audio
                $<TARGET_FILE_DIR:bliss>/audio
        ${BLISS_EXTRA_SPRITE_COMMANDS}
        DEPENDS bliss)
    # The pages' classic scripts share one global scope: bliss.js may not declare a global a page
    # declares (emscripten's `var ENV`, emitted when anything calls getenv, against game.html's
    # `const ENV`: no game page booted, engine r17-r19). tools/check_web_globals.js fails the build.
    find_program(BLISS_NODE_CHECK NAMES node node.exe HINTS "$ENV{EMSDK_NODE}")
    if(BLISS_NODE_CHECK)
        add_custom_target(bliss_web_globals ALL
            COMMAND "${BLISS_NODE_CHECK}" "${CMAKE_CURRENT_SOURCE_DIR}/tools/check_web_globals.js"
                    "$<TARGET_FILE_DIR:bliss>"
            COMMENT "the web pages' scripts share one global scope without a clash")
        add_dependencies(bliss_web_globals bliss_pages bliss)
    else()
        message(WARNING "no node: tools/check_web_globals.js will not check the web pages' globals")
    endif()
    if(BLISS_SHIP AND CMAKE_BUILD_TYPE STREQUAL "Release")
        # minify the shell, move the maps out (after the pages are copied)
        find_program(BLISS_NODE NAMES node node.exe HINTS "$ENV{EMSDK_NODE}" REQUIRED)
        add_custom_target(bliss_ship_finish ALL
            COMMAND "${BLISS_NODE}" "${CMAKE_CURRENT_SOURCE_DIR}/tools/ship_finish.js"
                    --dir "$<TARGET_FILE_DIR:bliss>" --maps "${CMAKE_BINARY_DIR}/maps"
            COMMENT "shipping build: minify the shell, keep the source maps apart")
        add_dependencies(bliss_ship_finish bliss_pages bliss)
    endif()
else()
    # --- Native: unit tests + smoke run --------------------------------------
    add_executable(bliss_tests tests/test_main.cpp)
    target_link_libraries(bliss_tests bliss_engine)

    add_executable(bliss_smoke shell/main.cpp ${BLISS_GAME_SOURCES})
    target_link_libraries(bliss_smoke bliss_engine)
    target_include_directories(bliss_smoke PRIVATE "${BLISS_SERIAL_DIR}")
    add_dependencies(bliss_smoke bliss_serial_tables)

    enable_testing()
    add_test(NAME unit COMMAND bliss_tests)
    add_test(NAME smoke COMMAND bliss_smoke)
    # the shell's downloads pool (shell/bliss_downloads.js): 64 slots, priority only a place in the queue
    # and materials naming one map share one fetch and decode (shell/rhi_lighting.js), let go after the last copy
    find_program(BLISS_NODE node)
    if(BLISS_NODE)
        add_test(NAME downloads_pool COMMAND ${BLISS_NODE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/downloads_pool.js)
        add_test(NAME texture_share COMMAND ${BLISS_NODE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/texture_share.js)
    endif()
    # one scene holding a whole game's rooms under raised project caps (its own process)
    add_test(NAME scene_capacity COMMAND bliss_smoke --scene-capacity)
    # an abort in a native executable prints and exits; it never waits on a dialog (no_dialogs.h)
    add_test(NAME no_dialogs COMMAND bliss_smoke --abort-test)
    set_tests_properties(no_dialogs PROPERTIES WILL_FAIL TRUE TIMEOUT 60)
    add_test(NAME library_stress COMMAND bliss_smoke --library-stress)
    add_test(NAME library_stress_budget COMMAND bliss_smoke --library-stress budget)
    add_test(NAME physics_scale COMMAND bliss_smoke --physics-scale)
    add_test(NAME house_physics COMMAND bliss_smoke --house-physics)
    add_test(NAME residency COMMAND bliss_smoke --residency)
    add_test(NAME wake_scale COMMAND bliss_smoke --wake-scale)
    # the house's scale (41k objects): the "only what changed" paths are the full walks' bytes
    add_test(NAME web_perf COMMAND bliss_smoke --web-perf)
    # the player's pad tuning and rebinds are never sim state; the D-pad driver for UI screens
    add_test(NAME input_settings COMMAND bliss_smoke --input-settings)
    # saves: write-verify-swap, a reload at every point, a full store, damage, export / import, the UI scale
    add_test(NAME saves COMMAND bliss_smoke --saves)
    # a game's data pack: tools/data_pack.py writes one, the engine reads it back (before bliss_init)
    add_test(NAME data_pack COMMAND ${CMAKE_COMMAND} -DPYTHON=${Python3_EXECUTABLE} -DSMOKE=$<TARGET_FILE:bliss_smoke>
             -DSRC=${CMAKE_CURRENT_SOURCE_DIR} -DOUT=${CMAKE_CURRENT_BINARY_DIR}/data_pack_test.bdp
             -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/data_pack_test.cmake)
    # the importer's material map formats (tools/mesh_compiler.py --map-format / --base-format)
    add_test(NAME mesh_compiler_maps COMMAND ${Python3_EXECUTABLE} "${CMAKE_CURRENT_SOURCE_DIR}/tests/mesh_compiler_maps.py")
    # the materials' wear block, read as the advanced model reads it (no browser; skipped without node)
    find_program(BLISS_NODE_TEST NAMES node node.exe HINTS "$ENV{EMSDK_NODE}")
    if(BLISS_NODE_TEST)
        add_test(NAME wear_params COMMAND "${BLISS_NODE_TEST}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/wear_params.js"
                 "${CMAKE_CURRENT_SOURCE_DIR}/../project/assets")
    endif()
    # captions, reduced motion, readable text: and none of it sim state
    add_test(NAME accessibility COMMAND bliss_smoke --accessibility)
    add_test(NAME ui_text_area COMMAND bliss_smoke --ui-text-area)
    add_test(NAME scale COMMAND bliss_smoke --scale)
    add_test(NAME docview COMMAND bliss_smoke --docview)
    # world_view_ready: what a page judges, and when a load or the camera makes it start over
    add_test(NAME view_ready COMMAND bliss_smoke --view-ready)
    # silhouette outlines (docs/lighting.md > Outlines): the list the renderer reads, and no sim state in it
    add_test(NAME outline COMMAND bliss_smoke --outline)
    # a leap is a speed, the same at any tick rate (drawn poses between ticks)
    add_test(NAME leap COMMAND bliss_smoke --leap)
    # what a frame hook moves is drawn where the hook put it, not at its last ticks' places
    add_test(NAME frame_moved COMMAND bliss_smoke --frame-moved)
endif()

# Test executables for XBoing
#
# Convention: one test file per source module — tests/test_<module>.c
# All tests link against cmocka and the project include/ directory.

# Homebrew paths: cmocka headers and libraries live in per-package Cellar dirs.
link_directories(${CMOCKA_LIBRARY_DIRS})
include_directories(${CMOCKA_INCLUDE_DIRS})

# cmocka 2.0 headers use ##__VA_ARGS__ (GNU extension) which Clang rejects
# under -Wpedantic -Werror.  Suppress for all test TUs that include cmocka.h.
check_c_compiler_flag(-Wno-gnu-zero-variadic-macro-arguments HAVE_WNO_GNU_VA)
if(HAVE_WNO_GNU_VA)
    set(CMOCKA_WARNING_FIXUPS -Wno-gnu-zero-variadic-macro-arguments)
endif()

# Helper function: add a CMocka test executable and register it with ctest.

function(xboing_add_test NAME)
    add_executable(${NAME} ${NAME}.c)
    target_include_directories(${NAME} PRIVATE
        ${CMAKE_SOURCE_DIR}/include
    )
    target_compile_options(${NAME} PRIVATE ${XBOING_STRICT_WARNINGS} -Werror ${CMOCKA_WARNING_FIXUPS})
    target_link_libraries(${NAME} PRIVATE ${CMOCKA_LIBRARIES})
    add_test(NAME ${NAME} COMMAND ${NAME})
endfunction()

# --- Test targets -----------------------------------------------------------

xboing_add_test(test_skeleton)

# Ball physics characterization tests (bead n9e.1)
# Links ball_math.c directly — no X11, no game binary.
add_executable(test_ball_math test_ball_math.c ${CMAKE_SOURCE_DIR}/src/ball_math.c)
target_include_directories(test_ball_math PRIVATE
    ${CMAKE_SOURCE_DIR}/include
)
target_compile_options(test_ball_math PRIVATE ${XBOING_STRICT_WARNINGS} -Werror ${CMOCKA_WARNING_FIXUPS})
target_link_libraries(test_ball_math PRIVATE ${CMOCKA_LIBRARIES} m)
add_test(NAME test_ball_math COMMAND test_ball_math)

# Scoring characterization tests (bead n9e.2)
# Links score_logic library — no X11, no game binary.
add_executable(test_score test_score.c)
target_compile_options(test_score PRIVATE ${XBOING_STRICT_WARNINGS} -Werror ${CMOCKA_WARNING_FIXUPS})
target_link_libraries(test_score PRIVATE score_logic ${CMOCKA_LIBRARIES})
add_test(NAME test_score COMMAND test_score)

# Legacy characterization tests (test_level_parse, test_blocks) moved to
# original/ — they compile legacy .c files that depend on X11 headers.

# XDG path resolution tests (bead xboing-ifb.2)
# Links paths.c directly — no X11, no game binary.
# Keep failed test fixtures in the build tree while exercising CWD fallback.
set(PATH_TEST_DIR "${CMAKE_CURRENT_BINARY_DIR}/path-fixtures")
file(COPY "${CMAKE_SOURCE_DIR}/levels" "${CMAKE_SOURCE_DIR}/sounds" DESTINATION "${PATH_TEST_DIR}")
add_executable(test_paths test_paths.c ${CMAKE_SOURCE_DIR}/src/paths.c)
target_include_directories(test_paths PRIVATE
    ${CMAKE_SOURCE_DIR}/include
)
target_compile_options(test_paths PRIVATE ${XBOING_STRICT_WARNINGS} -Werror ${CMOCKA_WARNING_FIXUPS})
target_compile_definitions(test_paths PRIVATE ${XBOING_SECURE_ENV_DEFS})
target_link_libraries(test_paths PRIVATE checked_fs ${CMOCKA_LIBRARIES})

# setgid privilege helper tests — links sys_priv.c directly.
add_executable(test_sys_priv test_sys_priv.c ${CMAKE_SOURCE_DIR}/src/sys_priv.c)
target_include_directories(test_sys_priv PRIVATE
    ${CMAKE_SOURCE_DIR}/include
)
target_compile_options(test_sys_priv PRIVATE ${XBOING_STRICT_WARNINGS} -Werror ${CMOCKA_WARNING_FIXUPS})
target_link_libraries(test_sys_priv PRIVATE ${CMOCKA_LIBRARIES})

# Block-type → sound-name mapping tests (bead xboing-c-cfy, Component 3a).
# Pure C, no SDL2.  Exhaustive per peer review B2.
add_executable(test_block_sound test_block_sound.c)
target_compile_options(test_block_sound PRIVATE ${XBOING_STRICT_WARNINGS} -Werror ${CMOCKA_WARNING_FIXUPS})
target_link_libraries(test_block_sound PRIVATE block_sound ${CMOCKA_LIBRARIES})
add_test(NAME test_block_sound COMMAND test_block_sound)

# Strict-integer parsing tests (bead xboing-c-r68).  Pure C, no SDL2.
add_executable(test_parse_util test_parse_util.c)
target_compile_options(test_parse_util PRIVATE ${XBOING_STRICT_WARNINGS} -Werror ${CMOCKA_WARNING_FIXUPS})
target_link_libraries(test_parse_util PRIVATE parse_util ${CMOCKA_LIBRARIES})
add_test(NAME test_parse_util COMMAND test_parse_util)

# Collision classifier tests (bead xboing-c-83u).  Pure C, no SDL2.
# Exercises the original-faithful bbox-vs-triangle classifier — pinning
# trivial cases, first-contact on each face, adjacency suppression, the
# seam scenario, and corner combinations on an isolated block.
add_executable(test_block_system_check_region test_block_system_check_region.c)
target_compile_options(test_block_system_check_region PRIVATE ${XBOING_STRICT_WARNINGS} -Werror ${CMOCKA_WARNING_FIXUPS})
target_link_libraries(test_block_system_check_region PRIVATE block_system ${CMOCKA_LIBRARIES})
add_test(NAME test_block_system_check_region COMMAND test_block_system_check_region)

# Sprite catalog header-only tests (basket 1: block animation frame selection — beads ejn, qe2, ax9, agi)
# sprite_catalog.h is header-only static inline; depends on block_types.h.
add_executable(test_sprite_catalog test_sprite_catalog.c)
target_include_directories(test_sprite_catalog PRIVATE
    ${CMAKE_SOURCE_DIR}/include
    ${CMAKE_SOURCE_DIR}/src
)
target_compile_options(test_sprite_catalog PRIVATE ${XBOING_STRICT_WARNINGS} -Werror ${CMOCKA_WARNING_FIXUPS})
target_link_libraries(test_sprite_catalog PRIVATE ${CMOCKA_LIBRARIES})
add_test(NAME test_sprite_catalog COMMAND test_sprite_catalog)

# Game render geometry tests (basket 2 PR #103 Copilot review F1: composite text
# centering math had no automated coverage). Tests block_overlay_text_pos which
# is a static inline in include/game_render.h.
add_executable(test_game_render_geometry test_game_render_geometry.c)
target_include_directories(test_game_render_geometry PRIVATE
    ${CMAKE_SOURCE_DIR}/include
)
target_compile_options(test_game_render_geometry PRIVATE ${XBOING_STRICT_WARNINGS} -Werror ${CMOCKA_WARNING_FIXUPS})
target_link_libraries(test_game_render_geometry PRIVATE ${CMOCKA_LIBRARIES})
add_test(NAME test_game_render_geometry COMMAND test_game_render_geometry)
add_test(NAME test_paths COMMAND test_paths)
set_tests_properties(test_paths PROPERTIES WORKING_DIRECTORY "${PATH_TEST_DIR}")
add_test(NAME test_sys_priv COMMAND test_sys_priv)

# Regression guard for the -scores fix: on a non-setgid build (no shared
# board) `xboing -scores` must print the personal table and must NOT
# reference the Debian /var/games path. The test process is never setgid
# and sets no XBOING_SCORE_FILE, so the global branch is skipped.
if(TARGET xboing)
    find_package(Python3 COMPONENTS Interpreter QUIET)
    if(Python3_Interpreter_FOUND)
        add_test(NAME test_cli_output COMMAND "${Python3_EXECUTABLE}" -B
            "${CMAKE_CURRENT_SOURCE_DIR}/test_cli_output.py")
        set_tests_properties(test_cli_output PROPERTIES
            ENVIRONMENT "XBOING_TEST_BUILD=$<TARGET_FILE_DIR:xboing>" TIMEOUT 60)
    else()
        message(STATUS "Python 3 unavailable: skipping CLI output tests")
    endif()
    add_test(NAME test_scores_no_var_games_leak COMMAND $<TARGET_FILE:xboing> -scores)
    set_tests_properties(test_scores_no_var_games_leak PROPERTIES
        # XBOING_SCORE_FILE= clears any inherited value: print_scores treats an
        # empty string as "no global board" (xboing_score_file[0]=='\0'), keeping
        # the test hermetic regardless of the developer/CI environment.
        ENVIRONMENT "XDG_DATA_HOME=${CMAKE_CURRENT_BINARY_DIR}/scores-test-home;SDL_VIDEODRIVER=dummy;SDL_AUDIODRIVER=dummy;XBOING_SCORE_FILE="
        PASS_REGULAR_EXPRESSION "[Pp]ersonal"
        FAIL_REGULAR_EXPRESSION "/var/games")
endif()

# Legacy characterization tests (test_save_load, test_state_machine) moved to
# original/ — they include X11 headers for legacy struct definitions.

# Jammy's SDL dummy driver cannot create custom cursors or grab the mouse.
# Keep the virtual display running between SDL shutdown and reinitialization.
function(xboing_window_test name)
    if(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND SDL2_VERSION VERSION_LESS "2.24")
        add_test(NAME ${name} COMMAND xvfb-run -a -s "-screen 0 1280x1024x24 -noreset"
            $<TARGET_FILE:${name}>)
        set_tests_properties(${name} PROPERTIES RUN_SERIAL TRUE
            ENVIRONMENT "SDL_VIDEODRIVER=x11;SDL_RENDER_DRIVER=software;SDL_AUDIODRIVER=dummy")
    else()
        add_test(NAME ${name} COMMAND ${name})
        set_tests_properties(${name} PROPERTIES ENVIRONMENT "SDL_VIDEODRIVER=dummy;SDL_AUDIODRIVER=dummy")
    endif()
endfunction()

# SDL2 renderer lifecycle tests (bead xboing-oaa.1)
# Links against the sdl2_renderer static library.
if(SDL2_FOUND)
    add_executable(test_sdl2_renderer test_sdl2_renderer.c)
    target_compile_options(test_sdl2_renderer PRIVATE ${XBOING_STRICT_WARNINGS} -Werror ${CMOCKA_WARNING_FIXUPS})
    target_link_libraries(test_sdl2_renderer PRIVATE sdl2_renderer ${CMOCKA_LIBRARIES})
    xboing_window_test(test_sdl2_renderer)
endif()

# SDL2 texture cache tests (bead xboing-oaa.2)
# Links against sdl2_texture and sdl2_renderer static libraries.
# Uses SDL_VIDEODRIVER=dummy and real PNGs from assets/images/.
if(SDL2_FOUND AND SDL2_image_FOUND)
    add_executable(test_sdl2_texture test_sdl2_texture.c)
    target_include_directories(test_sdl2_texture PRIVATE ${CMAKE_SOURCE_DIR}/src)
    target_compile_options(test_sdl2_texture PRIVATE ${XBOING_STRICT_WARNINGS} -Werror ${CMOCKA_WARNING_FIXUPS})
    target_link_libraries(test_sdl2_texture PRIVATE
        sdl2_texture sdl2_renderer ${CMOCKA_LIBRARIES})
    add_test(NAME test_sdl2_texture COMMAND test_sdl2_texture)
    # Keep the empty-directory fixture in the build tree. A link lets the
    # texture count test see asset additions and deletions immediately.
    file(MAKE_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/texture-fixtures")
    file(CREATE_LINK "${CMAKE_SOURCE_DIR}/assets"
        "${CMAKE_CURRENT_BINARY_DIR}/texture-fixtures/assets" SYMBOLIC)
    set_tests_properties(test_sdl2_texture PROPERTIES
        ENVIRONMENT "SDL_VIDEODRIVER=dummy"
        WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/texture-fixtures")
endif()

# SDL2 font rendering tests (bead xboing-oaa.3)
# Links against sdl2_font and sdl2_renderer static libraries.
# Uses SDL_VIDEODRIVER=dummy and real TTFs from assets/fonts/.
if(SDL2_FOUND AND SDL2_ttf_FOUND)
    add_executable(test_sdl2_font test_sdl2_font.c)
    target_compile_options(test_sdl2_font PRIVATE ${XBOING_STRICT_WARNINGS} -Werror ${CMOCKA_WARNING_FIXUPS})
    target_link_libraries(test_sdl2_font PRIVATE
        sdl2_font sdl2_renderer ${CMOCKA_LIBRARIES})
    add_test(NAME test_sdl2_font COMMAND test_sdl2_font)
    set_tests_properties(test_sdl2_font PROPERTIES
        ENVIRONMENT "SDL_VIDEODRIVER=dummy"
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})
endif()

# SDL2 color system tests (bead xboing-oaa.4)
# Pure data tests — no video driver needed, but SDL2 headers required.
if(SDL2_FOUND)
    add_executable(test_sdl2_color test_sdl2_color.c)
    target_compile_options(test_sdl2_color PRIVATE ${XBOING_STRICT_WARNINGS} -Werror ${CMOCKA_WARNING_FIXUPS})
    target_link_libraries(test_sdl2_color PRIVATE sdl2_color ${CMOCKA_LIBRARIES})
    add_test(NAME test_sdl2_color COMMAND test_sdl2_color)
endif()

# SDL2 cursor management tests (bead xboing-oaa.5)
if(SDL2_FOUND)
    add_executable(test_sdl2_cursor test_sdl2_cursor.c)
    target_compile_options(test_sdl2_cursor PRIVATE ${XBOING_STRICT_WARNINGS} -Werror ${CMOCKA_WARNING_FIXUPS})
    # src/ for the generated sdl2_cursor_bitmaps.h asset-validity test.
    target_include_directories(test_sdl2_cursor PRIVATE ${CMAKE_SOURCE_DIR}/src)
    target_link_libraries(test_sdl2_cursor PRIVATE sdl2_cursor ${CMOCKA_LIBRARIES})
    xboing_window_test(test_sdl2_cursor)
endif()

# SDL2 render regions tests (bead xboing-oaa.6)
# Pure data tests — no video driver needed, but SDL2 headers required.
if(SDL2_FOUND)
    add_executable(test_sdl2_regions test_sdl2_regions.c)
    target_compile_options(test_sdl2_regions PRIVATE ${XBOING_STRICT_WARNINGS} -Werror ${CMOCKA_WARNING_FIXUPS})
    target_link_libraries(test_sdl2_regions PRIVATE sdl2_regions ${CMOCKA_LIBRARIES})
    add_test(NAME test_sdl2_regions COMMAND test_sdl2_regions)
endif()

# SDL2 audio system tests (bead xboing-0lu.1)
# Links against sdl2_audio static library.
# Uses SDL_AUDIODRIVER=dummy for headless CI testing.
# Loads real WAV files from sounds/ directory.
if(SDL2_FOUND AND SDL2_mixer_FOUND)
    add_executable(test_sdl2_audio test_sdl2_audio.c)
    target_compile_options(test_sdl2_audio PRIVATE ${XBOING_STRICT_WARNINGS} -Werror ${CMOCKA_WARNING_FIXUPS})
    target_link_libraries(test_sdl2_audio PRIVATE sdl2_audio ${CMOCKA_LIBRARIES})
    add_test(NAME test_sdl2_audio COMMAND test_sdl2_audio)
    set_tests_properties(test_sdl2_audio PROPERTIES
        ENVIRONMENT "SDL_AUDIODRIVER=dummy"
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})

    # Audio name validation (bead xboing-c-cfy, Component 3b).
    # Catches misnamed string literals like the "hyperspace" → "hypspc"
    # bug from PR #138, plus exercises Component 1's call log.
    add_executable(test_audio_name_validation test_audio_name_validation.c)
    target_compile_options(test_audio_name_validation PRIVATE ${XBOING_STRICT_WARNINGS} -Werror ${CMOCKA_WARNING_FIXUPS})
    target_link_libraries(test_audio_name_validation PRIVATE sdl2_audio block_sound ${CMOCKA_LIBRARIES})
    add_test(NAME test_audio_name_validation COMMAND test_audio_name_validation)
    set_tests_properties(test_audio_name_validation PROPERTIES
        ENVIRONMENT "SDL_AUDIODRIVER=dummy"
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})
endif()

# SDL2 input mapping tests (bead xboing-cks.3)
# Pure data tests — synthesizes SDL_Event structs directly.
# No video or audio driver needed.
if(SDL2_FOUND)
    add_executable(test_sdl2_input test_sdl2_input.c)
    target_compile_options(test_sdl2_input PRIVATE ${XBOING_STRICT_WARNINGS} -Werror ${CMOCKA_WARNING_FIXUPS})
    target_link_libraries(test_sdl2_input PRIVATE sdl2_input ${CMOCKA_LIBRARIES})
    add_test(NAME test_sdl2_input COMMAND test_sdl2_input)
endif()

# Game state machine tests (bead xboing-cks.2)
# Pure logic tests — no SDL2, video, or audio driver needed.
add_executable(test_sdl2_state test_sdl2_state.c)
target_compile_options(test_sdl2_state PRIVATE ${XBOING_STRICT_WARNINGS} -Werror ${CMOCKA_WARNING_FIXUPS})
target_link_libraries(test_sdl2_state PRIVATE sdl2_state ${CMOCKA_LIBRARIES})
add_test(NAME test_sdl2_state COMMAND test_sdl2_state)

# Fixed-timestep game loop tests (bead xboing-cks.1)
# Pure logic tests — no SDL2, video, or audio driver needed.
# Synthetic time injection makes all tests deterministic.
add_executable(test_sdl2_loop test_sdl2_loop.c)
target_compile_options(test_sdl2_loop PRIVATE ${XBOING_STRICT_WARNINGS} -Werror ${CMOCKA_WARNING_FIXUPS})
target_link_libraries(test_sdl2_loop PRIVATE sdl2_loop ${CMOCKA_LIBRARIES})
add_test(NAME test_sdl2_loop COMMAND test_sdl2_loop)

# CLI option parsing tests (bead xboing-1fr.4)
# Pure logic tests — no SDL2, video, or audio driver needed.
add_executable(test_sdl2_cli test_sdl2_cli.c)
target_compile_options(test_sdl2_cli PRIVATE ${XBOING_STRICT_WARNINGS} -Werror ${CMOCKA_WARNING_FIXUPS})
target_link_libraries(test_sdl2_cli PRIVATE sdl2_cli ${CMOCKA_LIBRARIES})
add_test(NAME test_sdl2_cli COMMAND test_sdl2_cli)

# Ball physics system tests (bead xboing-1ka.1)
# Pure logic tests — no SDL2, X11, video, or audio driver needed.
# Links against ball_system static library (includes ball_math.c + libm).
add_executable(test_ball_system test_ball_system.c)
target_compile_options(test_ball_system PRIVATE ${XBOING_STRICT_WARNINGS} -Werror ${CMOCKA_WARNING_FIXUPS})
target_link_libraries(test_ball_system PRIVATE ball_system ${CMOCKA_LIBRARIES})
add_test(NAME test_ball_system COMMAND test_ball_system)

# Block grid system tests (bead xboing-1ka.2)
# Pure logic tests — no SDL2, X11, video, or audio driver needed.
# Links against block_system static library (includes score_logic.c).
add_executable(test_block_system test_block_system.c)
target_compile_options(test_block_system PRIVATE ${XBOING_STRICT_WARNINGS} -Werror ${CMOCKA_WARNING_FIXUPS})
target_link_libraries(test_block_system PRIVATE block_system ${CMOCKA_LIBRARIES})
add_test(NAME test_block_system COMMAND test_block_system)

# Block explosion state machine tests (basket 3, xboing-c-tmr).
# Pure logic — no SDL2 link required.
add_executable(test_block_system_explosion test_block_system_explosion.c)
target_compile_options(test_block_system_explosion PRIVATE ${XBOING_STRICT_WARNINGS} -Werror ${CMOCKA_WARNING_FIXUPS})
target_link_libraries(test_block_system_explosion PRIVATE block_system ${CMOCKA_LIBRARIES})
add_test(NAME test_block_system_explosion COMMAND test_block_system_explosion)

# Paddle system tests (bead xboing-1ka.3)
# Pure logic tests — no SDL2, X11, video, or audio driver needed.
# Links against paddle_system static library.
add_executable(test_paddle_system test_paddle_system.c)
target_compile_options(test_paddle_system PRIVATE ${XBOING_STRICT_WARNINGS} -Werror ${CMOCKA_WARNING_FIXUPS})
target_link_libraries(test_paddle_system PRIVATE paddle_system ${CMOCKA_LIBRARIES})
add_test(NAME test_paddle_system COMMAND test_paddle_system)

# Gun/bullet system tests (bead xboing-1ka.4)
# Pure logic tests — no SDL2, X11, video, or audio driver needed.
# Links against gun_system static library.
add_executable(test_gun_system test_gun_system.c)
target_compile_options(test_gun_system PRIVATE ${XBOING_STRICT_WARNINGS} -Werror ${CMOCKA_WARNING_FIXUPS})
target_link_libraries(test_gun_system PRIVATE gun_system ${CMOCKA_LIBRARIES})
add_test(NAME test_gun_system COMMAND test_gun_system)

# Score display system tests (bead xboing-1ka.5)
# Pure logic tests — no SDL2, X11, video, or audio driver needed.
# Links against score_system static library (includes score_logic.c).
add_executable(test_score_system test_score_system.c)
target_compile_options(test_score_system PRIVATE ${XBOING_STRICT_WARNINGS} -Werror ${CMOCKA_WARNING_FIXUPS})
target_link_libraries(test_score_system PRIVATE score_system ${CMOCKA_LIBRARIES})
add_test(NAME test_score_system COMMAND test_score_system)

# Level file loading system tests (bead xboing-1ka.6)
# Pure logic tests — no SDL2, X11, video, or audio driver needed.
# Links against level_system static library.
# Tests load real level files from the source levels/ directory.
add_executable(test_level_system test_level_system.c)
target_compile_definitions(test_level_system PRIVATE
    LEVELS_DIR="${CMAKE_SOURCE_DIR}/levels"
)
target_compile_options(test_level_system PRIVATE ${XBOING_STRICT_WARNINGS} -Werror ${CMOCKA_WARNING_FIXUPS})
target_link_libraries(test_level_system PRIVATE level_system ${CMOCKA_LIBRARIES})
add_test(NAME test_level_system COMMAND test_level_system)

# Special/power-up system tests (bead xboing-qf4.1)
# Pure logic tests — no SDL2, X11, video, or audio driver needed.
# Links against special_system static library.
add_executable(test_special_system test_special_system.c)
target_compile_options(test_special_system PRIVATE ${XBOING_STRICT_WARNINGS} -Werror ${CMOCKA_WARNING_FIXUPS})
target_link_libraries(test_special_system PRIVATE special_system ${CMOCKA_LIBRARIES})
add_test(NAME test_special_system COMMAND test_special_system)

# Bonus tally sequence tests (bead xboing-qf4.2)
# Pure logic tests — no SDL2, X11, video, or audio driver needed.
# Links against bonus_system static library.
add_executable(test_bonus_system test_bonus_system.c)
target_compile_options(test_bonus_system PRIVATE ${XBOING_STRICT_WARNINGS} -Werror ${CMOCKA_WARNING_FIXUPS})
target_link_libraries(test_bonus_system PRIVATE bonus_system ${CMOCKA_LIBRARIES})
add_test(NAME test_bonus_system COMMAND test_bonus_system)

# Visual SFX system tests (bead xboing-qf4.3)
# Pure logic tests — no SDL2, X11, video, or audio driver needed.
# Links against sfx_system static library.
add_executable(test_sfx_system test_sfx_system.c)
target_compile_options(test_sfx_system PRIVATE ${XBOING_STRICT_WARNINGS} -Werror ${CMOCKA_WARNING_FIXUPS})
target_link_libraries(test_sfx_system PRIVATE sfx_system ${CMOCKA_LIBRARIES})
add_test(NAME test_sfx_system COMMAND test_sfx_system)

# EyeDude animated character system tests (bead xboing-qf4.5)
# Pure logic tests — no SDL2, X11, video, or audio driver needed.
# Links against eyedude_system static library.
add_executable(test_eyedude_system test_eyedude_system.c)
target_compile_options(test_eyedude_system PRIVATE ${XBOING_STRICT_WARNINGS} -Werror ${CMOCKA_WARNING_FIXUPS})
target_link_libraries(test_eyedude_system PRIVATE eyedude_system ${CMOCKA_LIBRARIES})
add_test(NAME test_eyedude_system COMMAND test_eyedude_system)

# Presents/splash screen sequencer tests (bead xboing-dm8.1)
# Pure logic tests — no SDL2, X11, video, or audio driver needed.
# Links against presents_system static library.
add_executable(test_presents_system test_presents_system.c)
target_compile_options(test_presents_system PRIVATE ${XBOING_STRICT_WARNINGS} -Werror ${CMOCKA_WARNING_FIXUPS})
target_link_libraries(test_presents_system PRIVATE presents_system ${CMOCKA_LIBRARIES})
add_test(NAME test_presents_system COMMAND test_presents_system)

# Intro and instructions screen sequencer tests (bead xboing-dm8.2)
# Pure logic tests — no SDL2, X11, video, or audio driver needed.
# Links against intro_system static library.
add_executable(test_intro_system test_intro_system.c)
target_compile_options(test_intro_system PRIVATE ${XBOING_STRICT_WARNINGS} -Werror ${CMOCKA_WARNING_FIXUPS})
target_link_libraries(test_intro_system PRIVATE intro_system ${CMOCKA_LIBRARIES})
add_test(NAME test_intro_system COMMAND test_intro_system)

# Demo and preview screen sequencer tests (bead xboing-dm8.3)
# Pure logic tests — no SDL2, X11, video, or audio driver needed.
# Links against demo_system static library.
add_executable(test_demo_system test_demo_system.c)
target_compile_options(test_demo_system PRIVATE ${XBOING_STRICT_WARNINGS} -Werror ${CMOCKA_WARNING_FIXUPS})
target_link_libraries(test_demo_system PRIVATE demo_system ${CMOCKA_LIBRARIES})
add_test(NAME test_demo_system COMMAND test_demo_system)

# Keys and editor controls screen sequencer tests (bead xboing-dm8.4)
# Pure logic tests — no SDL2, X11, video, or audio driver needed.
# Links against keys_system static library.
add_executable(test_keys_system test_keys_system.c)
target_compile_options(test_keys_system PRIVATE ${XBOING_STRICT_WARNINGS} -Werror ${CMOCKA_WARNING_FIXUPS})
target_link_libraries(test_keys_system PRIVATE keys_system ${CMOCKA_LIBRARIES})
add_test(NAME test_keys_system COMMAND test_keys_system)

# Modal input dialogue system tests (bead xboing-dm8.5)
# Pure logic tests — no SDL2, X11, video, or audio driver needed.
# Links against dialogue_system static library.
add_executable(test_dialogue_system test_dialogue_system.c)
target_compile_options(test_dialogue_system PRIVATE ${XBOING_STRICT_WARNINGS} -Werror ${CMOCKA_WARNING_FIXUPS})
target_link_libraries(test_dialogue_system PRIVATE dialogue_system ${CMOCKA_LIBRARIES})
add_test(NAME test_dialogue_system COMMAND test_dialogue_system)

# High score display screen sequencer tests (bead xboing-dm8.6)
# Pure logic tests — no SDL2, X11, video, or audio driver needed.
# Links against highscore_system static library.
add_executable(test_highscore_system test_highscore_system.c)
target_compile_options(test_highscore_system PRIVATE ${XBOING_STRICT_WARNINGS} -Werror ${CMOCKA_WARNING_FIXUPS})
target_link_libraries(test_highscore_system PRIVATE highscore_system ${CMOCKA_LIBRARIES})
add_test(NAME test_highscore_system COMMAND test_highscore_system)

# Message display system tests (bead xboing-dm8.7)
# Pure logic tests — no SDL2, X11, video, or audio driver needed.
# Links against message_system static library.
add_executable(test_message_system test_message_system.c)
target_compile_options(test_message_system PRIVATE ${XBOING_STRICT_WARNINGS} -Werror ${CMOCKA_WARNING_FIXUPS})
target_link_libraries(test_message_system PRIVATE message_system ${CMOCKA_LIBRARIES})
add_test(NAME test_message_system COMMAND test_message_system)

# High score JSON I/O tests (bead xboing-1fr.1)
# Tests JSON read/write round-trips, sorting, insertion, ranking, and error handling.
# Links against highscore_io static library (which depends on highscore_system for types).
add_executable(test_highscore_io test_highscore_io.c)
target_compile_options(test_highscore_io PRIVATE ${XBOING_STRICT_WARNINGS} -Werror ${CMOCKA_WARNING_FIXUPS})
target_link_libraries(test_highscore_io PRIVATE highscore_io ${CMOCKA_LIBRARIES})
add_test(NAME test_highscore_io COMMAND test_highscore_io)

# Save game JSON I/O tests (bead xboing-1fr.2)
# Tests JSON read/write round-trips, file operations, error handling.
# Links against savegame_io static library.
add_executable(test_savegame_io test_savegame_io.c)
target_compile_options(test_savegame_io PRIVATE ${XBOING_STRICT_WARNINGS} -Werror ${CMOCKA_WARNING_FIXUPS})
target_link_libraries(test_savegame_io PRIVATE savegame_io ${CMOCKA_LIBRARIES})
add_test(NAME test_savegame_io COMMAND test_savegame_io)

# Level editor system tests (bead xboing-9pl.1)
# Pure logic tests — no SDL2, X11, video, or audio driver needed.
# Links against editor_system static library.
add_executable(test_editor_system test_editor_system.c)
target_compile_options(test_editor_system PRIVATE ${XBOING_STRICT_WARNINGS} -Werror ${CMOCKA_WARNING_FIXUPS})
target_link_libraries(test_editor_system PRIVATE editor_system ${CMOCKA_LIBRARIES})
add_test(NAME test_editor_system COMMAND test_editor_system)

# TOML config I/O tests (bead xboing-1fr.3)
# Tests TOML read/write round-trips, parsing, file operations, error handling.
# Links against config_io static library.
add_executable(test_config_io test_config_io.c)
target_compile_options(test_config_io PRIVATE ${XBOING_STRICT_WARNINGS} -Werror ${CMOCKA_WARNING_FIXUPS})
target_link_libraries(test_config_io PRIVATE config_io ${CMOCKA_LIBRARIES})
add_test(NAME test_config_io COMMAND test_config_io)

add_executable(test_private_writes test_private_writes.c)
target_compile_options(test_private_writes PRIVATE ${XBOING_STRICT_WARNINGS} -Werror ${CMOCKA_WARNING_FIXUPS})
target_link_libraries(test_private_writes PRIVATE config_io savegame_io highscore_io ${CMOCKA_LIBRARIES})
add_test(NAME test_private_writes COMMAND test_private_writes)

# Editor round-trip tests — save level file → load → verify grid matches.
# Tests character mapping exhaustively and file I/O round-trip cycle.
# Links against level_system (for load + char_to_block).
add_executable(test_editor_roundtrip test_editor_roundtrip.c)
target_compile_definitions(test_editor_roundtrip PRIVATE
    LEVELS_DIR="${CMAKE_SOURCE_DIR}/levels"
)
target_compile_options(test_editor_roundtrip PRIVATE ${XBOING_STRICT_WARNINGS} -Werror ${CMOCKA_WARNING_FIXUPS})
target_link_libraries(test_editor_roundtrip PRIVATE level_system ${CMOCKA_LIBRARIES})
add_test(NAME test_editor_roundtrip COMMAND test_editor_roundtrip)

# Exercise the same parser entry points on a bounded corpus in regular builds.
function(xboing_fuzz_smoke NAME LIBRARY)
    add_executable(test_${NAME} test_fuzz_driver.c ${NAME}.c)
    target_compile_options(test_${NAME} PRIVATE ${XBOING_STRICT_WARNINGS} -Werror)
    target_link_libraries(test_${NAME} PRIVATE ${LIBRARY})
    add_test(NAME test_${NAME} COMMAND test_${NAME})
endfunction()
xboing_fuzz_smoke(fuzz_config_io config_io)
xboing_fuzz_smoke(fuzz_highscore_io highscore_io)
xboing_fuzz_smoke(fuzz_savegame_io savegame_io)
xboing_fuzz_smoke(fuzz_level_parse level_system)

add_executable(test_fuzz_input test_fuzz_input.c)
target_compile_options(test_fuzz_input PRIVATE ${XBOING_STRICT_WARNINGS} -Werror ${CMOCKA_WARNING_FIXUPS})
target_link_libraries(test_fuzz_input PRIVATE ${CMOCKA_LIBRARIES})
add_test(NAME test_fuzz_input COMMAND test_fuzz_input)

add_test(NAME test_bonus_fixture_files COMMAND gen_bonus_fixtures
    "${CMAKE_CURRENT_BINARY_DIR}/generated-bonus")

# Level parser fuzz test (clang only — requires libFuzzer).
# NOT registered as ctest — run manually: ./build/tests/fuzz_level_parse -max_total_time=30
if(CMAKE_C_COMPILER_ID STREQUAL "Clang")
    add_executable(fuzz_level_parse fuzz_level_parse.c)
    target_include_directories(fuzz_level_parse PRIVATE
        ${CMAKE_SOURCE_DIR}/include
    )
    target_compile_options(fuzz_level_parse PRIVATE
        -fsanitize=fuzzer,address,undefined -fno-omit-frame-pointer)
    target_link_options(fuzz_level_parse PRIVATE
        -fsanitize=fuzzer,address,undefined)
    target_link_libraries(fuzz_level_parse PRIVATE level_system)
    # Not a ctest target — fuzz tests run indefinitely by default

    # Helper: add a fuzz harness target (clang-only, not registered as ctest).
    function(xboing_add_fuzz_target NAME LINK_LIB)
        add_executable(${NAME} ${NAME}.c)
        target_include_directories(${NAME} PRIVATE ${CMAKE_SOURCE_DIR}/include)
        target_compile_options(${NAME} PRIVATE
            -fsanitize=fuzzer,address,undefined -fno-omit-frame-pointer)
        target_link_options(${NAME} PRIVATE
            -fsanitize=fuzzer,address,undefined)
        target_link_libraries(${NAME} PRIVATE ${LINK_LIB})
    endfunction()

    # Config TOML parser fuzz test (bead xboing-3w5.3)
    xboing_add_fuzz_target(fuzz_config_io config_io)

    # Highscore JSON parser fuzz test (bead xboing-3w5.3)
    xboing_add_fuzz_target(fuzz_highscore_io highscore_io)

    # Savegame JSON parser fuzz test (bead xboing-3w5.3)
    xboing_add_fuzz_target(fuzz_savegame_io savegame_io)
endif()

# Integration smoke test — full game_create/destroy lifecycle.
# Links all game_*.c integration sources + all static libraries.
# Uses SDL_VIDEODRIVER=dummy + SDL_AUDIODRIVER=dummy for headless operation.
if(SDL2_FOUND AND SDL2_image_FOUND AND SDL2_mixer_FOUND AND SDL2_ttf_FOUND)
    add_executable(test_integration_smoke
        test_integration_smoke.c
        ${CMAKE_SOURCE_DIR}/src/game_callbacks.c
        ${CMAKE_SOURCE_DIR}/src/game_init.c
        ${CMAKE_SOURCE_DIR}/src/game_input.c
        ${CMAKE_SOURCE_DIR}/src/game_modes.c
        ${CMAKE_SOURCE_DIR}/src/game_render.c
        ${CMAKE_SOURCE_DIR}/src/game_render_ui.c
        ${CMAKE_SOURCE_DIR}/src/game_rules.c
    )
    target_include_directories(test_integration_smoke PRIVATE
        ${CMAKE_SOURCE_DIR}/include
        ${CMAKE_SOURCE_DIR}/src
    )
    target_compile_options(test_integration_smoke PRIVATE ${XBOING_STRICT_WARNINGS} -Werror ${CMOCKA_WARNING_FIXUPS})
    target_link_libraries(test_integration_smoke PRIVATE
        # SDL2 platform
        sdl2_renderer sdl2_texture sdl2_font sdl2_audio sdl2_input
        sdl2_cursor sdl2_regions sdl2_state sdl2_loop sdl2_cli
        # Game systems
        ball_system block_system block_sound paddle_system gun_system score_system
        level_system special_system bonus_system sfx_system eyedude_system
        message_system editor_system
        # Persistence
        highscore_io savegame_io savegame_system config_io paths sys_priv
        # Math
        score_logic m
        # UI sequencers
        presents_system intro_system demo_system keys_system
        dialogue_system highscore_system
        # Test framework
        ${CMOCKA_LIBRARIES}
    )
    add_test(NAME test_integration_smoke COMMAND test_integration_smoke)
    set_tests_properties(test_integration_smoke PROPERTIES
        ENVIRONMENT "SDL_VIDEODRIVER=dummy;SDL_AUDIODRIVER=dummy"
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})

    # Attract-mode auto-cycle integration test (bead xboing-3w5.1.1)
    # Ticks the state machine thousands of frames, verifying the full
    # attract sequence: PRESENTS→INTRO→INSTRUCT→DEMO→KEYS→KEYSEDIT→PREVIEW→HIGHSCORE→INTRO
    add_executable(test_integration_autocycle
        test_integration_autocycle.c
        ${CMAKE_SOURCE_DIR}/src/game_callbacks.c
        ${CMAKE_SOURCE_DIR}/src/game_init.c
        ${CMAKE_SOURCE_DIR}/src/game_input.c
        ${CMAKE_SOURCE_DIR}/src/game_modes.c
        ${CMAKE_SOURCE_DIR}/src/game_render.c
        ${CMAKE_SOURCE_DIR}/src/game_render_ui.c
        ${CMAKE_SOURCE_DIR}/src/game_rules.c
    )
    target_include_directories(test_integration_autocycle PRIVATE
        ${CMAKE_SOURCE_DIR}/include
        ${CMAKE_SOURCE_DIR}/src
    )
    target_compile_options(test_integration_autocycle PRIVATE ${XBOING_STRICT_WARNINGS} -Werror ${CMOCKA_WARNING_FIXUPS})
    target_link_libraries(test_integration_autocycle PRIVATE
        sdl2_renderer sdl2_texture sdl2_font sdl2_audio sdl2_input
        sdl2_cursor sdl2_regions sdl2_state sdl2_loop sdl2_cli
        ball_system block_system block_sound paddle_system gun_system score_system
        level_system special_system bonus_system sfx_system eyedude_system
        message_system editor_system
        highscore_io savegame_io savegame_system config_io paths sys_priv
        score_logic m
        presents_system intro_system demo_system keys_system
        dialogue_system highscore_system
        ${CMOCKA_LIBRARIES}
    )
    add_test(NAME test_integration_autocycle COMMAND test_integration_autocycle)
    set_tests_properties(test_integration_autocycle PROPERTIES
        ENVIRONMENT "SDL_VIDEODRIVER=dummy;SDL_AUDIODRIVER=dummy"
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
        TIMEOUT 60)

    # Mode handler crash test (bead xboing-3w5.1.2)
    # Force-transitions to each of 12 registered modes, ticks N frames,
    # verifies no crashes.  Also tests dialogue push/pop and rapid transitions.
    add_executable(test_integration_modes
        test_integration_modes.c
        ${CMAKE_SOURCE_DIR}/src/game_callbacks.c
        ${CMAKE_SOURCE_DIR}/src/game_init.c
        ${CMAKE_SOURCE_DIR}/src/game_input.c
        ${CMAKE_SOURCE_DIR}/src/game_modes.c
        ${CMAKE_SOURCE_DIR}/src/game_render.c
        ${CMAKE_SOURCE_DIR}/src/game_render_ui.c
        ${CMAKE_SOURCE_DIR}/src/game_rules.c
    )
    target_include_directories(test_integration_modes PRIVATE
        ${CMAKE_SOURCE_DIR}/include
        ${CMAKE_SOURCE_DIR}/src
    )
    # Exercise large and missing account records without changing the host's users.
    target_compile_definitions(test_integration_modes PRIVATE getpwuid_r=test_lookup_player)
    target_compile_options(test_integration_modes PRIVATE ${XBOING_STRICT_WARNINGS} -Werror ${CMOCKA_WARNING_FIXUPS})
    target_link_libraries(test_integration_modes PRIVATE
        sdl2_renderer sdl2_texture sdl2_font sdl2_audio sdl2_input
        sdl2_cursor sdl2_regions sdl2_state sdl2_loop sdl2_cli
        ball_system block_system block_sound paddle_system gun_system score_system
        level_system special_system bonus_system sfx_system eyedude_system
        message_system editor_system
        highscore_io savegame_io savegame_system config_io paths sys_priv
        score_logic m
        presents_system intro_system demo_system keys_system
        dialogue_system highscore_system
        ${CMOCKA_LIBRARIES}
    )
    xboing_window_test(test_integration_modes)
    set_tests_properties(test_integration_modes PROPERTIES
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})

    # Helper: add an integration test that links the full game stack.
    # All integration tests share the same source + library set.
    # Extra source files can be passed after the test name.
    function(xboing_add_integration_test NAME)
        add_executable(${NAME}
            ${NAME}.c
            ${ARGN}
            ${CMAKE_SOURCE_DIR}/src/game_callbacks.c
            ${CMAKE_SOURCE_DIR}/src/game_init.c
            ${CMAKE_SOURCE_DIR}/src/game_input.c
            ${CMAKE_SOURCE_DIR}/src/game_modes.c
            ${CMAKE_SOURCE_DIR}/src/game_render.c
            ${CMAKE_SOURCE_DIR}/src/game_render_ui.c
            ${CMAKE_SOURCE_DIR}/src/game_rules.c
        )
        target_include_directories(${NAME} PRIVATE
            ${CMAKE_SOURCE_DIR}/include
            ${CMAKE_SOURCE_DIR}/src
        )
        target_compile_options(${NAME} PRIVATE ${XBOING_STRICT_WARNINGS} -Werror ${CMOCKA_WARNING_FIXUPS})
        target_link_libraries(${NAME} PRIVATE
            sdl2_renderer sdl2_texture sdl2_font sdl2_audio sdl2_input
            sdl2_cursor sdl2_regions sdl2_state sdl2_loop sdl2_cli
            ball_system block_system block_sound paddle_system gun_system score_system
            level_system special_system bonus_system sfx_system eyedude_system
            message_system editor_system
            highscore_io savegame_io savegame_system config_io paths sys_priv
            score_logic m
            presents_system intro_system demo_system keys_system
            dialogue_system highscore_system
            ${CMOCKA_LIBRARIES}
        )
        add_test(NAME ${NAME} COMMAND ${NAME})
        set_tests_properties(${NAME} PROPERTIES
            ENVIRONMENT "SDL_VIDEODRIVER=dummy;SDL_AUDIODRIVER=dummy"
            WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})
    endfunction()

    # Gameplay integration test (bead xboing-3w5.1.3)
    # Enters GAME mode, verifies state initialization, block loading,
    # ball/paddle state, and extended gameplay ticking.
    xboing_add_integration_test(test_integration_gameplay)
    xboing_add_integration_test(test_gameplay_pixels)
    # Keep the test independent of installed releases and user preferences.
    target_compile_definitions(test_gameplay_pixels PRIVATE
        XBOING_DATA_DIR="${CMAKE_SOURCE_DIR}/assets")
    set(gameplay_environment
        "SDL_RENDER_DRIVER=software" "XDG_DATA_DIRS=${CMAKE_CURRENT_BINARY_DIR}/pixel-data"
        "XDG_CONFIG_HOME=${CMAKE_CURRENT_BINARY_DIR}/pixel-config"
        "XDG_DATA_HOME=${CMAKE_CURRENT_BINARY_DIR}/pixel-home" "XBOING_SCORE_FILE="
        "XBOING_LEVELS_DIR=${CMAKE_SOURCE_DIR}/levels" "XBOING_SOUND_DIR=${CMAKE_SOURCE_DIR}/sounds")
    set_property(TEST test_gameplay_pixels APPEND PROPERTY ENVIRONMENT ${gameplay_environment})
    add_custom_target(gameplay-pixels
        COMMAND ${CMAKE_COMMAND} -E env ${gameplay_environment}
            SDL_VIDEODRIVER=x11 SDL_AUDIODRIVER=dummy XBOING_CAPTURE_GAMEPLAY=1
            xvfb-run -a $<TARGET_FILE:test_gameplay_pixels>
        DEPENDS test_gameplay_pixels
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
        VERBATIM)

    # Game rules regression tests (xboing-c-qnk)
    # Verifies reverse clears at level advance and ball death.
    xboing_add_integration_test(test_game_rules)

    # Game callbacks regression tests (xboing-c-6x0)
    # Verifies DEATH_BLK clears block and transitions correct ball to BALL_POP.
    xboing_add_integration_test(test_game_callbacks)

    # Savegame system capture/restore round-trip (bead xboing-c-1d0, Phase 5).
    # Builds a real game_ctx_t, mutates state, captures, restores, asserts.
    xboing_add_integration_test(test_savegame_system)

    # RNG seeding contract (bead xboing-c-hty).  Pins the caller-seeds
    # invariant: game_create never calls srand, game_seed_rng_default is
    # the production policy entry point.
    xboing_add_integration_test(test_rng_seeding)

    # Editor integration test (bead xboing-3w5.1.4)
    # Enters EDIT mode, draws blocks, clears grid, tests play-test
    # transitions and editor key commands through the full stack.
    xboing_add_integration_test(test_integration_editor)

    # Input replay smoke test (bead xboing-3w5.2.1)
    # Tests the replay infrastructure: synthetic key injection, scripted
    # mode transitions, game start from attract, pause, and extended
    # gameplay with active input.
    xboing_add_integration_test(test_replay_smoke test_replay.c)

    # Golden attract cycle test (bead xboing-3w5.2.2)
    # Records mode transitions during the deterministic attract cycle
    # and verifies determinism, mode sequence, and transition timing.
    xboing_add_integration_test(test_golden_attract test_replay.c)

    # Gameplay replay test (bead xboing-3w5.2.3)
    # Scripted gameplay session: game start, paddle movement, shooting,
    # pause/unpause, extended play — all via input replay.
    xboing_add_integration_test(test_replay_gameplay test_replay.c)
    target_compile_definitions(test_replay_gameplay PRIVATE
        XBOING_DATA_DIR="${CMAKE_SOURCE_DIR}/assets"
        XBOING_TEST_ROOT="${CMAKE_SOURCE_DIR}")

    # All-levels verification test (bead xboing-imr.6.3)
    # Loads all 80 level files, verifies parse success, block count,
    # title, time bonus, and ticks 100 gameplay frames per level.
    xboing_add_integration_test(test_integration_all_levels)
    set_tests_properties(test_integration_all_levels PROPERTIES TIMEOUT 120)

    # Specials panel coordinate and NULL-guard tests (bead xboing-dze)
    # Exercises game_render_specials_coords() (pure, no SDL2) and the NULL-ctx
    # guard in game_render_specials().  Uses SDL_VIDEODRIVER=dummy for headless
    # operation — the coord tests never touch the renderer.
    xboing_add_integration_test(test_game_render_specials)

    xboing_add_integration_test(test_keybindings)
    set_tests_properties(test_keybindings PROPERTIES TIMEOUT 30)

    xboing_add_integration_test(test_attract_screenshots)
    target_compile_definitions(test_attract_screenshots PRIVATE
        XBOING_DATA_DIR="${CMAKE_SOURCE_DIR}/assets")
    set_property(TEST test_attract_screenshots APPEND PROPERTY ENVIRONMENT ${gameplay_environment})
    set_tests_properties(test_attract_screenshots PROPERTIES
        TIMEOUT 120
        WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}"
        LABELS "visual")

    # Convenience target: cmake --build build-coverage --target test-coverage
    # Requires: build with --coverage flags:
    #   cmake -B build-coverage -DCMAKE_BUILD_TYPE=Debug \
    #     -DCMAKE_C_FLAGS="--coverage -fprofile-arcs -ftest-coverage"
    #   cmake --build build-coverage
    #   cmake --build build-coverage --target test-coverage
    add_custom_target(test-coverage
        COMMAND ${CMAKE_COMMAND} -E env
            SDL_VIDEODRIVER=dummy SDL_AUDIODRIVER=dummy
            ${CMAKE_CTEST_COMMAND} --test-dir ${CMAKE_BINARY_DIR}
            --output-on-failure
        COMMAND lcov --capture --directory ${CMAKE_BINARY_DIR}
            --output-file ${CMAKE_BINARY_DIR}/coverage.info
            --ignore-errors mismatch --quiet
        COMMAND lcov --remove ${CMAKE_BINARY_DIR}/coverage.info
            "/usr/*" "*/tests/*"
            --output-file ${CMAKE_BINARY_DIR}/coverage-src.info
            --ignore-errors unused --quiet
        COMMAND lcov --summary ${CMAKE_BINARY_DIR}/coverage-src.info
        COMMENT "Running all tests and generating coverage report"
        USES_TERMINAL
        VERBATIM
    )

    # Convenience target: cmake --build build --target test-integration
    add_custom_target(test-integration
        COMMAND ${CMAKE_COMMAND} -E env
            SDL_VIDEODRIVER=dummy SDL_AUDIODRIVER=dummy
            ${CMAKE_CTEST_COMMAND} --test-dir ${CMAKE_BINARY_DIR}
            -R "test_integration_|test_replay_|test_golden_"
            --output-on-failure
        COMMENT "Running integration, replay, and golden tests with SDL dummy drivers"
        USES_TERMINAL
        VERBATIM
    )
endif()

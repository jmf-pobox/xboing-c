/* mkdtemp is a POSIX.1-2001 XSI extension; _DEFAULT_SOURCE enables it on
 * glibc without conflicting with -Wpedantic. */
#define _DEFAULT_SOURCE

/*
 * test_paths.c — Unit tests for XDG path resolution module.
 *
 * Bead xboing-ifb.2: XDG Base Directory path resolution.
 *
 * All tests use paths_init_explicit() with injected env values —
 * no real environment manipulation needed.  Tests that check file
 * existence use copies of ./levels/ and ./sounds/ in the build tree.
 *
 * Tests are organized by API function group.
 */

#include <setjmp.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#include <cmocka.h>

#include "../src/checked_input.h"
#include "paths.h"

/* =========================================================================
 * Hermetic temp-tree helpers
 * ========================================================================= */

/*
 * Keep private trees in CTest's working directory, including XDG overrides.
 * Returns the root path in out_root (must be at least 64 bytes).
 * subdir (e.g. "xboing/levels") is created under the root.
 * Returns 0 on success, -1 on failure.
 */
static int make_temp_tree(char *out_root, size_t root_size, const char *subdir)
{
    char tmpl[] = "test_paths_XXXXXX";
    if (sizeof(tmpl) > root_size || mkdtemp(tmpl) == NULL)
        return -1;
    memcpy(out_root, tmpl, strlen(tmpl) + 1);

    /* Create <root>/<subdir> recursively (two levels at most). */
    char path[256];
    snprintf(path, sizeof(path), "%s/%s", out_root, subdir);
    /* Create first component. */
    char tmp2[256];
    snprintf(tmp2, sizeof(tmp2), "%s", path);
    char *slash = strchr(tmp2 + strlen(out_root) + 1, '/');
    if (slash != NULL)
    {
        *slash = '\0';
        if (mkdir(tmp2, 0700) != 0)
        {
            rmdir(out_root);
            return -1;
        }
    }
    if (mkdir(path, 0700) != 0)
    {
        if (slash != NULL)
        {
            rmdir(tmp2);
        }
        rmdir(out_root);
        return -1;
    }
    return 0;
}

/*
 * Remove a two-level temp tree: <root>/xboing/<subdir> and parents.
 * Only removes what make_temp_tree created — does not recurse arbitrarily.
 */
static void remove_temp_tree(const char *root, const char *subdir)
{
    char path[256];
    snprintf(path, sizeof(path), "%s/%s", root, subdir);
    rmdir(path);

    /* Remove <root>/xboing if present. */
    snprintf(path, sizeof(path), "%s/xboing", root);
    rmdir(path);

    rmdir(root);
}

/* =========================================================================
 * Group 1: Initialization (paths_init_explicit)
 * ========================================================================= */

/* TC-01: HOME unset returns PATHS_NO_HOME. */
static void test_init_no_home(void **state)
{
    (void)state;
    paths_config_t cfg;
    paths_status_t st = paths_init_explicit(&cfg, NULL, NULL, NULL, NULL, NULL, NULL, NULL);
    assert_int_equal(st, PATHS_NO_HOME);
}

/* TC-02: HOME empty string returns PATHS_NO_HOME. */
static void test_init_empty_home(void **state)
{
    (void)state;
    paths_config_t cfg;
    paths_status_t st = paths_init_explicit(&cfg, "", NULL, NULL, NULL, NULL, NULL, NULL);
    assert_int_equal(st, PATHS_NO_HOME);
}

/* TC-03: XDG defaults populated when vars unset. */
static void test_init_xdg_defaults(void **state)
{
    (void)state;
    paths_config_t cfg;
    paths_status_t st = paths_init_explicit(&cfg, "/home/test", NULL, NULL, NULL, NULL, NULL, NULL);
    assert_int_equal(st, PATHS_OK);
    assert_string_equal(cfg.home, "/home/test");
    assert_string_equal(cfg.xdg_data_home, "/home/test/.local/share");
    assert_string_equal(cfg.xdg_config_home, "/home/test/.config");
    assert_int_equal(cfg.xdg_data_dirs_count, 2);
    assert_string_equal(cfg.xdg_data_dirs[0], "/usr/local/share");
    assert_string_equal(cfg.xdg_data_dirs[1], "/usr/share");
}

/* TC-04: Explicit XDG vars override defaults. */
static void test_init_explicit_xdg(void **state)
{
    (void)state;
    paths_config_t cfg;
    paths_status_t st = paths_init_explicit(&cfg, "/home/test", "/data/share", "/data/config",
                                            "/opt/share:/custom/share", NULL, NULL, NULL);
    assert_int_equal(st, PATHS_OK);
    assert_string_equal(cfg.xdg_data_home, "/data/share");
    assert_string_equal(cfg.xdg_config_home, "/data/config");
    assert_int_equal(cfg.xdg_data_dirs_count, 2);
    assert_string_equal(cfg.xdg_data_dirs[0], "/opt/share");
    assert_string_equal(cfg.xdg_data_dirs[1], "/custom/share");
}

/* TC-05: Colon-separated DATA_DIRS parsing with many entries. */
static void test_init_data_dirs_parsing(void **state)
{
    (void)state;
    paths_config_t cfg;
    paths_status_t st = paths_init_explicit(&cfg, "/home/test", NULL, NULL,
                                            "/a:/b:/c:/d:/e:/f:/g:/h", NULL, NULL, NULL);
    assert_int_equal(st, PATHS_OK);
    assert_int_equal(cfg.xdg_data_dirs_count, PATHS_MAX_DATA_DIRS);
    assert_string_equal(cfg.xdg_data_dirs[0], "/a");
    assert_string_equal(cfg.xdg_data_dirs[7], "/h");
}

/* TC-06: Excess DATA_DIRS entries are truncated at PATHS_MAX_DATA_DIRS. */
static void test_init_data_dirs_truncation(void **state)
{
    (void)state;
    paths_config_t cfg;
    paths_status_t st = paths_init_explicit(&cfg, "/home/test", NULL, NULL,
                                            "/1:/2:/3:/4:/5:/6:/7:/8:/9:/10", NULL, NULL, NULL);
    assert_int_equal(st, PATHS_OK);
    assert_int_equal(cfg.xdg_data_dirs_count, PATHS_MAX_DATA_DIRS);
    assert_string_equal(cfg.xdg_data_dirs[7], "/8");
}

/* TC-07: Trailing slashes stripped from all paths. */
static void test_init_trailing_slash(void **state)
{
    (void)state;
    paths_config_t cfg;
    paths_status_t st =
        paths_init_explicit(&cfg, "/home/test/", "/data/share/", "/data/config/",
                            "/opt/share/:/usr/share/", "/levels/", "/sounds/", NULL);
    assert_int_equal(st, PATHS_OK);
    assert_string_equal(cfg.home, "/home/test");
    assert_string_equal(cfg.xdg_data_home, "/data/share");
    assert_string_equal(cfg.xdg_config_home, "/data/config");
    assert_string_equal(cfg.xdg_data_dirs[0], "/opt/share");
    assert_string_equal(cfg.xboing_levels_dir, "/levels");
    assert_string_equal(cfg.xboing_sound_dir, "/sounds");
}

/* TC-08: Legacy env vars stored in config. */
static void test_init_legacy_env_vars(void **state)
{
    (void)state;
    paths_config_t cfg;
    paths_status_t st = paths_init_explicit(&cfg, "/home/test", NULL, NULL, NULL, "/my/levels",
                                            "/my/sounds", "/my/scores.dat");
    assert_int_equal(st, PATHS_OK);
    assert_string_equal(cfg.xboing_levels_dir, "/my/levels");
    assert_string_equal(cfg.xboing_sound_dir, "/my/sounds");
    assert_string_equal(cfg.xboing_score_file, "/my/scores.dat");
}

/* When the game is installed, its levels and sounds sit wherever the build
 * was told to put them — /usr/share/xboing for the .deb, somewhere else
 * under a different prefix.  cfg->install_data_dir holds that path, and a
 * lookup checks it before it checks the current folder, so on a machine
 * with the game installed it finds the installed copy and stops.  The
 * tests below would then never reach the current-folder case they are
 * checking.  Blanking that path makes a lookup behave as if the game were
 * not installed, so those tests give the same answer on every machine. */
static void ignore_local_installed_assets(paths_config_t *cfg)
{
    cfg->install_data_dir[0] = '\0';
}

/* =========================================================================
 * Group 2: Level file resolution (paths_level_file)
 * ========================================================================= */

static void test_checked_text(void **state)
{
    (void)state;
    char text[] = "A\n\r\033\177\xc2\x85\xe2\x80\xa8\u202e\u2066\u2069\u200f\u061cZÉ猫🎮";
    const char *expected = "AZÉ猫🎮";
    FILE *out = tmpfile();
    assert_non_null(out);
    size_t written = print_single_line(out, text);
    rewind(out);
    char line[64];
    char *read_line = fgets(line, sizeof(line), out);
    int close_status = fclose(out);
    assert_int_equal(written, strlen(expected));
    assert_non_null(read_line);
    assert_int_equal(close_status, 0);
    assert_string_equal(line, expected);
    single_line_copy(text, sizeof(text), text);
    assert_string_equal(text, expected);
    single_line_copy(line, 4, "ABÉ");
    assert_string_equal(line, "AB");
    const char *bad[] = {
        "\xc2", "\xe0\x80\x80", "\xed\xa0\x80", "\xf0\x80\x80\x80", "\xf4\x90\x80\x80",
        "\xff", "\xe2\x80\xa9"};
    for (size_t i = 0; i < sizeof(bad) / sizeof(*bad); i++)
        assert_false(checked_path_copy(line, sizeof(line), bad[i]));
    assert_false(checked_path_copy(line, sizeof(line), "ok/../other"));
    assert_string_equal(line, "");
    assert_false(checked_path_copy(line, 4, "A猫"));
    assert_string_equal(line, "");
    assert_true(checked_path_copy(line, 5, "A猫"));
    assert_string_equal(line, "A猫");
    assert_int_equal(printable_width("", 0), 0);
    assert_int_equal(printable_width("猫", 2), 0);
    assert_int_equal(printable_width("猫", 3), 3);
    assert_false(checked_child_path(line, sizeof(line), "abcde\xe2", "b"));
    assert_true(checked_child_path(line, 6, "./a", "b"));
    assert_string_equal(line, "./a/b");
    assert_false(checked_child_path(line, 5, "./a", "b"));
    assert_false(checked_child_path(line, 4, "./a", "b"));
    assert_false(checked_child_path(line, sizeof(line), "ok", "../other"));
}

static void test_long_search_list_keeps_complete_entries(void **state)
{
    (void)state;
    paths_config_t cfg;
    char dirs[PATHS_MAX_PATH * PATHS_MAX_DATA_DIRS + 64];
    memset(dirs, 'a', sizeof(dirs));
    memcpy(dirs, "/first:/", 8);
    memcpy(dirs + sizeof(dirs) - sizeof(":/last"), ":/last", sizeof(":/last"));
    assert_int_equal(paths_init_explicit(&cfg, "/home/test", NULL, NULL, dirs, NULL, NULL, NULL),
                     PATHS_OK);
    assert_int_equal(cfg.xdg_data_dirs_count, 2);
    assert_string_equal(cfg.xdg_data_dirs[0], "/first");
    assert_string_equal(cfg.xdg_data_dirs[1], "/last");
}

static void test_reject_invalid_roots(void **state)
{
    (void)state;
    paths_config_t cfg;
    const char *invalid[] = {"../home", "/data/../other", "data/..", "bad\nline", "bad\033name"};
    for (size_t i = 0; i < sizeof(invalid) / sizeof(invalid[0]); ++i)
    {
        assert_int_not_equal(
            paths_init_explicit(&cfg, invalid[i], NULL, NULL, NULL, NULL, NULL, NULL), PATHS_OK);
        assert_int_not_equal(
            paths_init_explicit(&cfg, "/home/test", invalid[i], NULL, NULL, NULL, NULL, NULL),
            PATHS_OK);
        assert_int_not_equal(
            paths_init_explicit(&cfg, "/home/test", NULL, NULL, NULL, NULL, NULL, invalid[i]),
            PATHS_OK);
    }
    assert_int_equal(paths_init_explicit(&cfg, "/home/José Smith", NULL, NULL,
                                         "/good:/bad/../dir:/last", "./levels", NULL, NULL),
                     PATHS_OK);
    assert_string_equal(cfg.home, "/home/José Smith");
    assert_int_equal(cfg.xdg_data_dirs_count, 2);
    assert_string_equal(cfg.xdg_data_dirs[1], "/last");
}

static void test_reject_asset_traversal(void **state)
{
    (void)state;
    paths_config_t cfg;
    char buf[PATHS_MAX_PATH];
    assert_int_equal(
        paths_init_explicit(&cfg, "/home/test", NULL, NULL, NULL, "./levels", NULL, NULL),
        PATHS_OK);
    assert_int_equal(paths_level_file(&cfg, "../levels/level01.data", buf, sizeof(buf)),
                     PATHS_NOT_FOUND);
    assert_int_equal(paths_level_file(&cfg, "./level01.data", buf, sizeof(buf)), PATHS_NOT_FOUND);
}

/* TC-09: Legacy env override — resolves if file exists. */
static void test_level_legacy_override(void **state)
{
    (void)state;
    paths_config_t cfg;
    /* Point legacy dir at the real ./levels directory. */
    paths_init_explicit(&cfg, "/home/test", NULL, NULL, NULL, "./levels", NULL, NULL);

    char buf[PATHS_MAX_PATH];
    paths_status_t st = paths_level_file(&cfg, "level01.data", buf, sizeof(buf));
    assert_int_equal(st, PATHS_OK);
    assert_string_equal(buf, "./levels/level01.data");
}

/* TC-10: CWD fallback finds real level files (dev mode). */
static void test_level_cwd_fallback(void **state)
{
    (void)state;
    paths_config_t cfg;
    /* No overrides, no XDG dirs that exist — should fall through to CWD. */
    paths_init_explicit(&cfg, "/nonexistent/home", NULL, NULL, "/nonexistent/share", NULL, NULL,
                        NULL);
    ignore_local_installed_assets(&cfg);

    char buf[PATHS_MAX_PATH];
    paths_status_t st = paths_level_file(&cfg, "level01.data", buf, sizeof(buf));
    assert_int_equal(st, PATHS_OK);
    assert_string_equal(buf, "levels/level01.data");
}

/* TC-11: File not found anywhere. */
static void test_level_not_found(void **state)
{
    (void)state;
    paths_config_t cfg;
    paths_init_explicit(&cfg, "/nonexistent/home", NULL, NULL, "/nonexistent/share", NULL, NULL,
                        NULL);

    char buf[PATHS_MAX_PATH];
    paths_status_t st = paths_level_file(&cfg, "nonexistent.data", buf, sizeof(buf));
    assert_int_equal(st, PATHS_NOT_FOUND);
}

/* TC-12: Buffer too small returns PATHS_TRUNCATED. */
static void test_level_buffer_truncated(void **state)
{
    (void)state;
    paths_config_t cfg;
    paths_init_explicit(&cfg, "/home/test", NULL, NULL, NULL, "./levels", NULL, NULL);

    char buf[5]; /* Too small for "levels/level01.data". */
    paths_status_t st = paths_level_file(&cfg, "level01.data", buf, sizeof(buf));
    assert_int_equal(st, PATHS_TRUNCATED);
}

/* TC-13: editor.data resolves via CWD fallback. */
static void test_level_editor_data(void **state)
{
    (void)state;
    paths_config_t cfg;
    paths_init_explicit(&cfg, "/nonexistent/home", NULL, NULL, "/nonexistent/share", NULL, NULL,
                        NULL);
    ignore_local_installed_assets(&cfg);

    char buf[PATHS_MAX_PATH];
    paths_status_t st = paths_level_file(&cfg, "editor.data", buf, sizeof(buf));
    assert_int_equal(st, PATHS_OK);
    assert_string_equal(buf, "levels/editor.data");
}

/* TC-14: demo.data resolves via CWD fallback. */
static void test_level_demo_data(void **state)
{
    (void)state;
    paths_config_t cfg;
    paths_init_explicit(&cfg, "/nonexistent/home", NULL, NULL, "/nonexistent/share", NULL, NULL,
                        NULL);
    ignore_local_installed_assets(&cfg);

    char buf[PATHS_MAX_PATH];
    paths_status_t st = paths_level_file(&cfg, "demo.data", buf, sizeof(buf));
    assert_int_equal(st, PATHS_OK);
    assert_string_equal(buf, "levels/demo.data");
}

/* TC-15: NULL filename returns PATHS_NOT_FOUND. */
static void test_level_null_filename(void **state)
{
    (void)state;
    paths_config_t cfg;
    paths_init_explicit(&cfg, "/home/test", NULL, NULL, NULL, NULL, NULL, NULL);

    char buf[PATHS_MAX_PATH];
    paths_status_t st = paths_level_file(&cfg, NULL, buf, sizeof(buf));
    assert_int_equal(st, PATHS_NOT_FOUND);
}

/* =========================================================================
 * Group 3: Sound file resolution (paths_sound_file)
 * ========================================================================= */

/* TC-16: Legacy env override — resolves if file exists. */
static void test_sound_legacy_override(void **state)
{
    (void)state;
    paths_config_t cfg;
    paths_init_explicit(&cfg, "/home/test", NULL, NULL, NULL, NULL, "./sounds", NULL);

    char buf[PATHS_MAX_PATH];
    paths_status_t st = paths_sound_file(&cfg, "balllost", buf, sizeof(buf));
    assert_int_equal(st, PATHS_OK);
    assert_string_equal(buf, "./sounds/balllost.au");
}

/* TC-17: CWD fallback finds real sound files (dev mode). */
static void test_sound_cwd_fallback(void **state)
{
    (void)state;
    paths_config_t cfg;
    paths_init_explicit(&cfg, "/nonexistent/home", NULL, NULL, "/nonexistent/share", NULL, NULL,
                        NULL);
    ignore_local_installed_assets(&cfg);

    char buf[PATHS_MAX_PATH];
    paths_status_t st = paths_sound_file(&cfg, "balllost", buf, sizeof(buf));
    assert_int_equal(st, PATHS_OK);
    assert_string_equal(buf, "sounds/balllost.au");
}

/* TC-18: .au extension appended automatically. */
static void test_sound_au_extension(void **state)
{
    (void)state;
    paths_config_t cfg;
    paths_init_explicit(&cfg, "/nonexistent/home", NULL, NULL, "/nonexistent/share", NULL, NULL,
                        NULL);
    ignore_local_installed_assets(&cfg);

    char buf[PATHS_MAX_PATH];
    paths_status_t st = paths_sound_file(&cfg, "ammo", buf, sizeof(buf));
    assert_int_equal(st, PATHS_OK);
    /* Verify the .au was appended. */
    assert_string_equal(buf, "sounds/ammo.au");
}

/* TC-19: Sound not found. */
static void test_sound_not_found(void **state)
{
    (void)state;
    paths_config_t cfg;
    paths_init_explicit(&cfg, "/nonexistent/home", NULL, NULL, "/nonexistent/share", NULL, NULL,
                        NULL);

    char buf[PATHS_MAX_PATH];
    paths_status_t st = paths_sound_file(&cfg, "nonexistent_sfx", buf, sizeof(buf));
    assert_int_equal(st, PATHS_NOT_FOUND);
}

/* TC-20: NULL sound name returns PATHS_NOT_FOUND. */
static void test_sound_null_name(void **state)
{
    (void)state;
    paths_config_t cfg;
    paths_init_explicit(&cfg, "/home/test", NULL, NULL, NULL, NULL, NULL, NULL);

    char buf[PATHS_MAX_PATH];
    paths_status_t st = paths_sound_file(&cfg, NULL, buf, sizeof(buf));
    assert_int_equal(st, PATHS_NOT_FOUND);
}

/* =========================================================================
 * Group 4: Score file resolution
 * ========================================================================= */

/* TC-21: Global score — legacy env override. */
static void test_score_global_legacy_override(void **state)
{
    (void)state;
    paths_config_t cfg;
    paths_init_explicit(&cfg, "/home/test", NULL, NULL, NULL, NULL, NULL, "/custom/scores.dat");

    char buf[PATHS_MAX_PATH];
    paths_status_t st = paths_score_file_global(&cfg, buf, sizeof(buf));
    assert_int_equal(st, PATHS_OK);
    assert_string_equal(buf, "/custom/scores.dat");
}

/* TC-22: Global score — defaults to /var/games/xboing/scores.dat (FHS 11.5)
 * when no env-var override is set.  The .deb postinst creates this
 * directory as root:games 2755 (NOT group-writable so games-group
 * members cannot replace files inside it) and pre-seeds both
 * scores.dat and scores.dat.lock as root:games 0664. */
static void test_score_global_fhs_default(void **state)
{
    (void)state;
    paths_config_t cfg;
    paths_init_explicit(&cfg, "/nonexistent/home", NULL, NULL, NULL, NULL, NULL, NULL);

    char buf[PATHS_MAX_PATH];
    paths_status_t st = paths_score_file_global(&cfg, buf, sizeof(buf));
    assert_int_equal(st, PATHS_OK);
    assert_string_equal(buf, "/var/games/xboing/scores.dat");
}

/* TC-23: Personal score — defaults to XDG on fresh install (no legacy file). */
static void test_score_personal_xdg_default(void **state)
{
    (void)state;
    paths_config_t cfg;
    paths_init_explicit(&cfg, "/nonexistent/home", NULL, NULL, NULL, NULL, NULL, NULL);

    char buf[PATHS_MAX_PATH];
    paths_status_t st = paths_score_file_personal(&cfg, buf, sizeof(buf));
    assert_int_equal(st, PATHS_OK);
    assert_string_equal(buf, "/nonexistent/home/.local/share/xboing/personal-scores.dat");
}

/* TC-24: Personal score — custom XDG_DATA_HOME reflected in path. */
static void test_score_personal_custom_xdg(void **state)
{
    (void)state;
    paths_config_t cfg;
    paths_init_explicit(&cfg, "/nonexistent/home", "/xdg/data", NULL, NULL, NULL, NULL, NULL);

    char buf[PATHS_MAX_PATH];
    paths_status_t st = paths_score_file_personal(&cfg, buf, sizeof(buf));
    assert_int_equal(st, PATHS_OK);
    assert_string_equal(buf, "/xdg/data/xboing/personal-scores.dat");
}

/* TC-24a: Global score — real paths_init() env path honors XBOING_SCORE_FILE.
 *
 * Unlike every other test here, this exercises paths_init() (the real
 * getenv path), not the paths_init_explicit() seam.  It is the regression
 * guard for the secure_score_file_env() portability shim: the test binary
 * is never setgid, so the shim must return the env value on every platform
 * (secure_getenv on glibc, issetugid()-gated getenv on macOS/BSD).  Before
 * the shim, this file did not even compile on macOS (bare secure_getenv).
 * The elevated "return NULL" branch cannot be unit-tested without an actual
 * setgid binary — TC-22 covers the resulting hard-coded fallback path. */
static void test_score_global_env_real_lookup(void **state)
{
    (void)state;
    /* Only the child changes the environment, even on early failure. */
    pid_t pid = fork();
    assert_true(pid >= 0);
    if (pid == 0)
    {
        paths_config_t cfg;
        char buf[PATHS_MAX_PATH];
        bool ok = setenv("HOME", "/home/test", 1) == 0 &&
                  setenv("XBOING_SCORE_FILE", "/custom/env/scores.dat", 1) == 0 &&
                  paths_init(&cfg) == PATHS_OK &&
                  paths_score_file_global(&cfg, buf, sizeof(buf)) == PATHS_OK &&
                  strcmp(buf, "/custom/env/scores.dat") == 0;
        _exit(ok ? EXIT_SUCCESS : EXIT_FAILURE);
    }
    int status;
    assert_int_equal(waitpid(pid, &status, 0), pid);
    assert_true(WIFEXITED(status));
    assert_int_equal(WEXITSTATUS(status), EXIT_SUCCESS);
}

/* =========================================================================
 * Group 5: Save file resolution
 * ========================================================================= */

/* TC-25: Save info — defaults to XDG on fresh install (no legacy file). */
static void test_save_info_xdg_default(void **state)
{
    (void)state;
    paths_config_t cfg;
    paths_init_explicit(&cfg, "/nonexistent/home", NULL, NULL, NULL, NULL, NULL, NULL);

    char buf[PATHS_MAX_PATH];
    paths_status_t st = paths_save_info(&cfg, buf, sizeof(buf));
    assert_int_equal(st, PATHS_OK);
    assert_string_equal(buf, "/nonexistent/home/.local/share/xboing/save-info.dat");
}

/* TC-26: Save level — defaults to XDG on fresh install (no legacy file). */
static void test_save_level_xdg_default(void **state)
{
    (void)state;
    paths_config_t cfg;
    paths_init_explicit(&cfg, "/nonexistent/home", NULL, NULL, NULL, NULL, NULL, NULL);

    char buf[PATHS_MAX_PATH];
    paths_status_t st = paths_save_level(&cfg, buf, sizeof(buf));
    assert_int_equal(st, PATHS_OK);
    assert_string_equal(buf, "/nonexistent/home/.local/share/xboing/save-level.dat");
}

/* =========================================================================
 * Group 6: Directory accessors
 * ========================================================================= */

/* TC-27: Levels readable dir — legacy override. */
static void test_levels_dir_readable_legacy(void **state)
{
    (void)state;
    paths_config_t cfg;
    paths_init_explicit(&cfg, "/home/test", NULL, NULL, NULL, "/custom/levels", NULL, NULL);

    char buf[PATHS_MAX_PATH];
    paths_status_t st = paths_levels_dir_readable(&cfg, buf, sizeof(buf));
    assert_int_equal(st, PATHS_OK);
    assert_string_equal(buf, "/custom/levels");
}

/* TC-28: Levels readable dir — falls back to the current folder when
 *         XDG_DATA_DIRS has no match.  Same answer whether or not the
 *         game is installed on this machine. */
static void test_levels_dir_readable_default(void **state)
{
    (void)state;
    paths_config_t cfg;
    paths_init_explicit(&cfg, "/home/test", NULL, NULL, "/nonexistent/share", NULL, NULL, NULL);
    ignore_local_installed_assets(&cfg);

    char buf[PATHS_MAX_PATH];
    paths_status_t st = paths_levels_dir_readable(&cfg, buf, sizeof(buf));
    assert_int_equal(st, PATHS_OK);
    assert_string_equal(buf, "levels");
}

/* TC-29: Sounds readable dir — legacy override. */
static void test_sounds_dir_readable_legacy(void **state)
{
    (void)state;
    paths_config_t cfg;
    paths_init_explicit(&cfg, "/home/test", NULL, NULL, NULL, NULL, "/custom/sounds", NULL);

    char buf[PATHS_MAX_PATH];
    paths_status_t st = paths_sounds_dir_readable(&cfg, buf, sizeof(buf));
    assert_int_equal(st, PATHS_OK);
    assert_string_equal(buf, "/custom/sounds");
}

/* TC-30: User data dir — XDG default. */
static void test_user_data_dir_default(void **state)
{
    (void)state;
    paths_config_t cfg;
    paths_init_explicit(&cfg, "/home/test", NULL, NULL, NULL, NULL, NULL, NULL);

    char buf[PATHS_MAX_PATH];
    paths_status_t st = paths_user_data_dir(&cfg, buf, sizeof(buf));
    assert_int_equal(st, PATHS_OK);
    assert_string_equal(buf, "/home/test/.local/share/xboing");
}

/* TC-31: User data dir — custom XDG_DATA_HOME. */
static void test_user_data_dir_custom(void **state)
{
    (void)state;
    paths_config_t cfg;
    paths_init_explicit(&cfg, "/home/test", "/custom/data", NULL, NULL, NULL, NULL, NULL);

    char buf[PATHS_MAX_PATH];
    paths_status_t st = paths_user_data_dir(&cfg, buf, sizeof(buf));
    assert_int_equal(st, PATHS_OK);
    assert_string_equal(buf, "/custom/data/xboing");
}

/* =========================================================================
 * Group 7: Install data dir + read/write directory accessors
 * ========================================================================= */

/* TC-32: paths_install_data_dir — success: XDG_DATA_DIRS contains a real
 *         readable xboing/levels dir. */
static void test_install_data_dir_success(void **state)
{
    (void)state;
    char root[64];
    assert_int_equal(make_temp_tree(root, sizeof(root), "xboing/levels"), 0);

    char xdg[256];
    snprintf(xdg, sizeof(xdg), "%s", root);

    paths_config_t cfg;
    paths_init_explicit(&cfg, "/home/test", NULL, NULL, xdg, NULL, NULL, NULL);

    char buf[PATHS_MAX_PATH];
    paths_status_t st = paths_install_data_dir(&cfg, "levels", buf, sizeof(buf));
    assert_int_equal(st, PATHS_OK);

    char expected[256];
    snprintf(expected, sizeof(expected), "%s/xboing/levels", root);
    assert_string_equal(buf, expected);

    remove_temp_tree(root, "xboing/levels");
}

/* TC-33: paths_install_data_dir — not found: XDG_DATA_DIRS has no xboing subdir. */
static void test_install_data_dir_not_found(void **state)
{
    (void)state;
    char root[64];
    /* Create root dir but NOT xboing/levels inside it. */
    char tmpl[] = "test_paths_XXXXXX";
    assert_non_null(mkdtemp(tmpl));
    memcpy(root, tmpl, strlen(tmpl) + 1);

    paths_config_t cfg;
    paths_init_explicit(&cfg, "/home/test", NULL, NULL, root, NULL, NULL, NULL);

    char buf[PATHS_MAX_PATH];
    paths_status_t st = paths_install_data_dir(&cfg, "levels", buf, sizeof(buf));
    assert_int_equal(st, PATHS_NOT_FOUND);

    rmdir(root);
}

/* TC-34: paths_install_data_dir — truncated: buf size 1 with a valid XDG
 *         entry.  Must return PATHS_TRUNCATED before opendir is reached
 *         (build_path detects truncation before the opendir call). */
static void test_install_data_dir_truncated(void **state)
{
    (void)state;
    char root[64];
    assert_int_equal(make_temp_tree(root, sizeof(root), "xboing/levels"), 0);

    paths_config_t cfg;
    paths_init_explicit(&cfg, "/home/test", NULL, NULL, root, NULL, NULL, NULL);

    char buf[1];
    paths_status_t st = paths_install_data_dir(&cfg, "levels", buf, sizeof(buf));
    assert_int_equal(st, PATHS_TRUNCATED);

    remove_temp_tree(root, "xboing/levels");
}

/* TC-35: paths_install_data_dir — NULL args each independently return
 *         PATHS_NOT_FOUND. */
static void test_install_data_dir_null_args(void **state)
{
    (void)state;
    paths_config_t cfg;
    paths_init_explicit(&cfg, "/home/test", NULL, NULL, NULL, NULL, NULL, NULL);
    char buf[PATHS_MAX_PATH];

    assert_int_equal(paths_install_data_dir(NULL, "levels", buf, sizeof(buf)), PATHS_NOT_FOUND);
    assert_int_equal(paths_install_data_dir(&cfg, NULL, buf, sizeof(buf)), PATHS_NOT_FOUND);
    assert_int_equal(paths_install_data_dir(&cfg, "levels", NULL, sizeof(buf)), PATHS_NOT_FOUND);
    assert_int_equal(paths_install_data_dir(&cfg, "levels", buf, 0), PATHS_NOT_FOUND);
}

/* TC-36: paths_levels_dir_readable — env override returned verbatim. */
static void test_levels_dir_readable_env_override(void **state)
{
    (void)state;
    paths_config_t cfg;
    paths_init_explicit(&cfg, "/home/test", NULL, NULL, NULL, "/some/path", NULL, NULL);

    char buf[PATHS_MAX_PATH];
    paths_status_t st = paths_levels_dir_readable(&cfg, buf, sizeof(buf));
    assert_int_equal(st, PATHS_OK);
    assert_string_equal(buf, "/some/path");
}

/* TC-37: paths_levels_dir_readable — install fallback via mkdtemp tree. */
static void test_levels_dir_readable_install_fallback(void **state)
{
    (void)state;
    char root[64];
    assert_int_equal(make_temp_tree(root, sizeof(root), "xboing/levels"), 0);

    paths_config_t cfg;
    paths_init_explicit(&cfg, "/home/test", NULL, NULL, root, NULL, NULL, NULL);

    char buf[PATHS_MAX_PATH];
    paths_status_t st = paths_levels_dir_readable(&cfg, buf, sizeof(buf));
    assert_int_equal(st, PATHS_OK);

    char expected[256];
    snprintf(expected, sizeof(expected), "%s/xboing/levels", root);
    assert_string_equal(buf, expected);

    remove_temp_tree(root, "xboing/levels");
}

/* TC-38: paths_levels_dir_readable — falls back to the current folder when
 *         XDG_DATA_DIRS points nowhere.  Same answer whether or not the
 *         game is installed on this machine. */
static void test_levels_dir_readable_cwd_fallback(void **state)
{
    (void)state;
    paths_config_t cfg;
    paths_init_explicit(&cfg, "/home/test", NULL, NULL, "/nonexistent/share", NULL, NULL, NULL);
    ignore_local_installed_assets(&cfg);

    char buf[PATHS_MAX_PATH];
    paths_status_t st = paths_levels_dir_readable(&cfg, buf, sizeof(buf));
    assert_int_equal(st, PATHS_OK);
    assert_string_equal(buf, "levels");
}

/* TC-39: paths_levels_dir_readable — truncated. */
static void test_levels_dir_readable_truncated(void **state)
{
    (void)state;
    paths_config_t cfg;
    paths_init_explicit(&cfg, "/home/test", NULL, NULL, NULL, "/some/long/path/here", NULL, NULL);

    char buf[1];
    paths_status_t st = paths_levels_dir_readable(&cfg, buf, sizeof(buf));
    assert_int_equal(st, PATHS_TRUNCATED);
}

/* TC-40: paths_levels_dir_readable — NULL args return PATHS_NOT_FOUND. */
static void test_levels_dir_readable_null_args(void **state)
{
    (void)state;
    paths_config_t cfg;
    paths_init_explicit(&cfg, "/home/test", NULL, NULL, NULL, NULL, NULL, NULL);
    char buf[PATHS_MAX_PATH];

    assert_int_equal(paths_levels_dir_readable(NULL, buf, sizeof(buf)), PATHS_NOT_FOUND);
    assert_int_equal(paths_levels_dir_readable(&cfg, NULL, sizeof(buf)), PATHS_NOT_FOUND);
    assert_int_equal(paths_levels_dir_readable(&cfg, buf, 0), PATHS_NOT_FOUND);
}

/* TC-41: paths_levels_dir_writable — env override returned verbatim. */
static void test_levels_dir_writable_env_override(void **state)
{
    (void)state;
    paths_config_t cfg;
    paths_init_explicit(&cfg, "/home/test", NULL, NULL, NULL, "/some/path", NULL, NULL);

    char buf[PATHS_MAX_PATH];
    paths_status_t st = paths_levels_dir_writable(&cfg, buf, sizeof(buf));
    assert_int_equal(st, PATHS_OK);
    assert_string_equal(buf, "/some/path");
}

/* TC-42: paths_levels_dir_writable — env override pointing at a read-only
 *         path is still returned (user assumes write-perm responsibility). */
static void test_levels_dir_writable_readonly_override(void **state)
{
    (void)state;
    paths_config_t cfg;
    /* /proc/1 is a real path that we can't write to — override still returned. */
    paths_init_explicit(&cfg, "/home/test", NULL, NULL, NULL, "/proc/1", NULL, NULL);

    char buf[PATHS_MAX_PATH];
    paths_status_t st = paths_levels_dir_writable(&cfg, buf, sizeof(buf));
    assert_int_equal(st, PATHS_OK);
    assert_string_equal(buf, "/proc/1");
}

/* TC-43: paths_levels_dir_writable — explicit XDG_DATA_HOME. */
static void test_levels_dir_writable_xdg_data_home(void **state)
{
    (void)state;
    paths_config_t cfg;
    paths_init_explicit(&cfg, "/home/user", "/data/share", NULL, NULL, NULL, NULL, NULL);

    char buf[PATHS_MAX_PATH];
    paths_status_t st = paths_levels_dir_writable(&cfg, buf, sizeof(buf));
    assert_int_equal(st, PATHS_OK);
    assert_string_equal(buf, "/data/share/xboing/levels");
}

/* TC-44: paths_levels_dir_writable — XDG_DATA_HOME unset, falls back to
 *         $HOME/.local/share/xboing/levels. */
static void test_levels_dir_writable_home_fallback(void **state)
{
    (void)state;
    paths_config_t cfg;
    paths_init_explicit(&cfg, "/home/user", NULL, NULL, NULL, NULL, NULL, NULL);

    char buf[PATHS_MAX_PATH];
    paths_status_t st = paths_levels_dir_writable(&cfg, buf, sizeof(buf));
    assert_int_equal(st, PATHS_OK);
    assert_string_equal(buf, "/home/user/.local/share/xboing/levels");
}

/* TC-45: paths_levels_dir_writable — truncated. */
static void test_levels_dir_writable_truncated(void **state)
{
    (void)state;
    paths_config_t cfg;
    paths_init_explicit(&cfg, "/home/user", "/data/share", NULL, NULL, NULL, NULL, NULL);

    char buf[1];
    paths_status_t st = paths_levels_dir_writable(&cfg, buf, sizeof(buf));
    assert_int_equal(st, PATHS_TRUNCATED);
}

/* TC-46: paths_levels_dir_writable — NULL args return PATHS_NOT_FOUND. */
static void test_levels_dir_writable_null_args(void **state)
{
    (void)state;
    paths_config_t cfg;
    paths_init_explicit(&cfg, "/home/user", NULL, NULL, NULL, NULL, NULL, NULL);
    char buf[PATHS_MAX_PATH];

    assert_int_equal(paths_levels_dir_writable(NULL, buf, sizeof(buf)), PATHS_NOT_FOUND);
    assert_int_equal(paths_levels_dir_writable(&cfg, NULL, sizeof(buf)), PATHS_NOT_FOUND);
    assert_int_equal(paths_levels_dir_writable(&cfg, buf, 0), PATHS_NOT_FOUND);
}

/* TC-47: paths_sounds_dir_readable — env override returned verbatim. */
static void test_sounds_dir_readable_env_override(void **state)
{
    (void)state;
    paths_config_t cfg;
    paths_init_explicit(&cfg, "/home/test", NULL, NULL, NULL, NULL, "/custom/sounds", NULL);

    char buf[PATHS_MAX_PATH];
    paths_status_t st = paths_sounds_dir_readable(&cfg, buf, sizeof(buf));
    assert_int_equal(st, PATHS_OK);
    assert_string_equal(buf, "/custom/sounds");
}

/* TC-48: paths_sounds_dir_readable — install fallback via mkdtemp tree. */
static void test_sounds_dir_readable_install_fallback(void **state)
{
    (void)state;
    char root[64];
    assert_int_equal(make_temp_tree(root, sizeof(root), "xboing/sounds"), 0);

    paths_config_t cfg;
    paths_init_explicit(&cfg, "/home/test", NULL, NULL, root, NULL, NULL, NULL);

    char buf[PATHS_MAX_PATH];
    paths_status_t st = paths_sounds_dir_readable(&cfg, buf, sizeof(buf));
    assert_int_equal(st, PATHS_OK);

    char expected[256];
    snprintf(expected, sizeof(expected), "%s/xboing/sounds", root);
    assert_string_equal(buf, expected);

    remove_temp_tree(root, "xboing/sounds");
}

/* TC-49: paths_sounds_dir_readable — falls back to the current folder when
 *         XDG_DATA_DIRS points nowhere.  Same answer whether or not the
 *         game is installed on this machine. */
static void test_sounds_dir_readable_cwd_fallback(void **state)
{
    (void)state;
    paths_config_t cfg;
    paths_init_explicit(&cfg, "/home/test", NULL, NULL, "/nonexistent/share", NULL, NULL, NULL);
    ignore_local_installed_assets(&cfg);

    char buf[PATHS_MAX_PATH];
    paths_status_t st = paths_sounds_dir_readable(&cfg, buf, sizeof(buf));
    assert_int_equal(st, PATHS_OK);
    assert_string_equal(buf, "sounds");
}

/* TC-50: paths_sounds_dir_readable — truncated. */
static void test_sounds_dir_readable_truncated(void **state)
{
    (void)state;
    paths_config_t cfg;
    paths_init_explicit(&cfg, "/home/test", NULL, NULL, NULL, NULL, "/custom/sounds", NULL);

    char buf[1];
    paths_status_t st = paths_sounds_dir_readable(&cfg, buf, sizeof(buf));
    assert_int_equal(st, PATHS_TRUNCATED);
}

/* TC-51: paths_sounds_dir_readable — NULL args return PATHS_NOT_FOUND. */
static void test_sounds_dir_readable_null_args(void **state)
{
    (void)state;
    paths_config_t cfg;
    paths_init_explicit(&cfg, "/home/test", NULL, NULL, NULL, NULL, NULL, NULL);
    char buf[PATHS_MAX_PATH];

    assert_int_equal(paths_sounds_dir_readable(NULL, buf, sizeof(buf)), PATHS_NOT_FOUND);
    assert_int_equal(paths_sounds_dir_readable(&cfg, NULL, sizeof(buf)), PATHS_NOT_FOUND);
    assert_int_equal(paths_sounds_dir_readable(&cfg, buf, 0), PATHS_NOT_FOUND);
}

/* =========================================================================
 * Group 8: Compiled install-prefix tier (install_data_dir)
 * ========================================================================= */

/* Create an empty file at path.  cmocka's assert_non_null longjmps the
 * running test on failure, matching the file's existing "assert on setup"
 * style (e.g. assert_non_null(mkdtemp(...))). */
static void touch_file(const char *path)
{
    FILE *f = fopen(path, "w");
    assert_non_null(f);
    fclose(f);
}

/* TC-52: compiled install-prefix tier resolves both the level file
 * (paths_level_file -> resolve_asset tier 4) and the levels directory
 * (paths_levels_dir_readable -> resolve_readable_dir tier 3) when
 * XDG_DATA_HOME and XDG_DATA_DIRS both miss.  Regression guard for
 * xboing-52j: fresh Homebrew installs on Apple Silicon put the compiled
 * prefix (/opt/homebrew/share/xboing) nowhere in $XDG_DATA_DIRS. */
static void test_install_prefix_resolves_level_and_dir(void **state)
{
    (void)state;

    char root[64];
    char tmpl[] = "test_paths_XXXXXX";
    assert_non_null(mkdtemp(tmpl));
    memcpy(root, tmpl, strlen(tmpl) + 1);

    char levels_dir[128];
    snprintf(levels_dir, sizeof(levels_dir), "%s/levels", root);
    assert_int_equal(mkdir(levels_dir, 0700), 0);

    char level_file[192];
    snprintf(level_file, sizeof(level_file), "%s/install_tier_level.data", levels_dir);
    touch_file(level_file);

    /* Empty XDG_DATA_HOME with no xboing/levels underneath it. */
    char xdg_home[64];
    char xdg_tmpl[] = "test_paths_XXXXXX";
    assert_non_null(mkdtemp(xdg_tmpl));
    memcpy(xdg_home, xdg_tmpl, strlen(xdg_tmpl) + 1);

    paths_config_t cfg;
    paths_status_t init_st = paths_init_explicit(&cfg, "/home/test", xdg_home, NULL,
                                                 "/nonexistent/share", NULL, NULL, NULL);
    assert_int_equal(init_st, PATHS_OK);

    /* Overwrite the compiled install-prefix field directly — the struct
     * is transparent and this field is the injection seam by design. */
    strncpy(cfg.install_data_dir, root, PATHS_MAX_PATH - 1);
    cfg.install_data_dir[PATHS_MAX_PATH - 1] = '\0';

    char buf[PATHS_MAX_PATH];
    paths_status_t level_st = paths_level_file(&cfg, "install_tier_level.data", buf, sizeof(buf));
    assert_int_equal(level_st, PATHS_OK);
    assert_string_equal(buf, level_file);

    char dir_buf[PATHS_MAX_PATH];
    paths_status_t dir_st = paths_levels_dir_readable(&cfg, dir_buf, sizeof(dir_buf));
    assert_int_equal(dir_st, PATHS_OK);
    assert_string_equal(dir_buf, levels_dir);

    unlink(level_file);
    rmdir(levels_dir);
    rmdir(root);
    rmdir(xdg_home);
}

/* TC-53: same fixture as TC-52, but with install_data_dir zeroed out —
 * the file becomes unreachable from any tier.  This proves TC-52's
 * PATHS_OK result actually depends on the install-prefix tier, not on
 * some other tier accidentally matching. */
static void test_install_prefix_absent_not_found(void **state)
{
    (void)state;

    char root[64];
    char tmpl[] = "test_paths_XXXXXX";
    assert_non_null(mkdtemp(tmpl));
    memcpy(root, tmpl, strlen(tmpl) + 1);

    char levels_dir[128];
    snprintf(levels_dir, sizeof(levels_dir), "%s/levels", root);
    assert_int_equal(mkdir(levels_dir, 0700), 0);

    char level_file[192];
    snprintf(level_file, sizeof(level_file), "%s/install_tier_level.data", levels_dir);
    touch_file(level_file);

    char xdg_home[64];
    char xdg_tmpl[] = "test_paths_XXXXXX";
    assert_non_null(mkdtemp(xdg_tmpl));
    memcpy(xdg_home, xdg_tmpl, strlen(xdg_tmpl) + 1);

    paths_config_t cfg;
    paths_status_t init_st = paths_init_explicit(&cfg, "/home/test", xdg_home, NULL,
                                                 "/nonexistent/share", NULL, NULL, NULL);
    assert_int_equal(init_st, PATHS_OK);

    /* Zero the install-prefix tier — same fixture as TC-52, but now
     * unreachable from any resolver tier. */
    cfg.install_data_dir[0] = '\0';

    char buf[PATHS_MAX_PATH];
    paths_status_t level_st = paths_level_file(&cfg, "install_tier_level.data", buf, sizeof(buf));
    assert_int_equal(level_st, PATHS_NOT_FOUND);

    unlink(level_file);
    rmdir(levels_dir);
    rmdir(root);
    rmdir(xdg_home);
}

/* TC-54: XDG_DATA_HOME (tier 3) shadows the compiled install prefix
 * (tier 4) when both hold a copy of the same file — a user's edited
 * ~/.local/share level must still win over the shipped copy. */
static void test_install_prefix_precedence_xdg_wins(void **state)
{
    (void)state;

    /* Install-prefix copy: <root>/levels/install_tier_level.data */
    char root[64];
    char tmpl[] = "test_paths_XXXXXX";
    assert_non_null(mkdtemp(tmpl));
    memcpy(root, tmpl, strlen(tmpl) + 1);

    char install_levels_dir[128];
    snprintf(install_levels_dir, sizeof(install_levels_dir), "%s/levels", root);
    assert_int_equal(mkdir(install_levels_dir, 0700), 0);

    char install_level_file[192];
    snprintf(install_level_file, sizeof(install_level_file), "%s/install_tier_level.data",
             install_levels_dir);
    touch_file(install_level_file);

    /* XDG_DATA_HOME copy: <xdg_root>/xboing/levels/install_tier_level.data */
    char xdg_root[64];
    char xdg_tmpl[] = "test_paths_XXXXXX";
    assert_non_null(mkdtemp(xdg_tmpl));
    memcpy(xdg_root, xdg_tmpl, strlen(xdg_tmpl) + 1);

    char xdg_xboing_dir[128];
    snprintf(xdg_xboing_dir, sizeof(xdg_xboing_dir), "%s/xboing", xdg_root);
    assert_int_equal(mkdir(xdg_xboing_dir, 0700), 0);

    char xdg_levels_dir[160];
    snprintf(xdg_levels_dir, sizeof(xdg_levels_dir), "%s/levels", xdg_xboing_dir);
    assert_int_equal(mkdir(xdg_levels_dir, 0700), 0);

    char xdg_level_file[192];
    snprintf(xdg_level_file, sizeof(xdg_level_file), "%s/install_tier_level.data", xdg_levels_dir);
    touch_file(xdg_level_file);

    paths_config_t cfg;
    paths_status_t init_st = paths_init_explicit(&cfg, "/home/test", xdg_root, NULL,
                                                 "/nonexistent/share", NULL, NULL, NULL);
    assert_int_equal(init_st, PATHS_OK);

    strncpy(cfg.install_data_dir, root, PATHS_MAX_PATH - 1);
    cfg.install_data_dir[PATHS_MAX_PATH - 1] = '\0';

    char buf[PATHS_MAX_PATH];
    paths_status_t level_st = paths_level_file(&cfg, "install_tier_level.data", buf, sizeof(buf));
    assert_int_equal(level_st, PATHS_OK);
    assert_string_equal(buf, xdg_level_file);

    unlink(install_level_file);
    rmdir(install_levels_dir);
    rmdir(root);
    unlink(xdg_level_file);
    rmdir(xdg_levels_dir);
    rmdir(xdg_xboing_dir);
    rmdir(xdg_root);
}

/* TC-55: mission m-2026-07-13-015 regression guard — when the install-prefix
 * join overflows PATHS_MAX_PATH, both resolve_asset (paths_level_file tier 4)
 * and resolve_readable_dir (paths_levels_dir_readable tier 3) must propagate
 * PATHS_TRUNCATED instead of silently falling through to the cwd tier.
 *
 * install_data_dir is filled to PATHS_MAX_PATH-1 (1023) non-slash 'a'
 * characters — the maximum that fits in the field alongside its NUL
 * terminator.  That is long enough to overflow both downstream joins:
 *   - resolve_asset:        "<1023 a's>/levels/trunc_probe.data" -> 1023 + 1
 *     + 6 + 1 + 16 = 1047 chars, vs. a 1024-byte buf (build_path's snprintf
 *     truncation check is `(size_t)n >= bufsize`, so 1047 >= 1024 trips it).
 *   - resolve_readable_dir: "<1023 a's>/levels" -> 1023 + 1 + 6 = 1030
 *     chars, vs. the same 1024-byte buf; 1030 >= 1024 also trips it.
 *
 * Only resolve_readable_dir (paths_levels_dir_readable, tier 3) is the
 * assertion that pins mission 015: without that fix it silently fell
 * through to the cwd tier and returned PATHS_NOT_FOUND (cwd has no
 * "levels" dir in the test's working directory). resolve_asset
 * (paths_level_file, tier 4) already propagated PATHS_TRUNCATED before
 * mission 015 -- correct since the original homebrew-fix commit
 * (ed25e9e) -- so its assertion below is a valid guard on resolve_asset's
 * truncation behavior but does not regress if mission 015 is reverted.
 */
static void test_install_prefix_truncated_propagates(void **state)
{
    (void)state;

    /* Empty XDG_DATA_HOME with no xboing/levels underneath it, and an
     * XDG_DATA_DIRS entry that misses too — same shape as TC-52/53/54 so
     * the install-prefix tier is the one actually reached. */
    char xdg_home[64];
    char xdg_tmpl[] = "test_paths_XXXXXX";
    assert_non_null(mkdtemp(xdg_tmpl));
    memcpy(xdg_home, xdg_tmpl, strlen(xdg_tmpl) + 1);

    paths_config_t cfg;
    paths_status_t init_st = paths_init_explicit(&cfg, "/home/test", xdg_home, NULL,
                                                 "/nonexistent/share", NULL, NULL, NULL);
    assert_int_equal(init_st, PATHS_OK);

    /* Overwrite the compiled install-prefix field directly with a filler
     * long enough that any "/levels/..." join off of it overflows
     * PATHS_MAX_PATH.  The struct is transparent and this field is the
     * injection seam by design (see TC-52). */
    memset(cfg.install_data_dir, 'a', PATHS_MAX_PATH - 1);
    cfg.install_data_dir[PATHS_MAX_PATH - 1] = '\0';

    char buf[PATHS_MAX_PATH];
    paths_status_t level_st = paths_level_file(&cfg, "trunc_probe.data", buf, sizeof(buf));
    assert_int_equal(level_st, PATHS_TRUNCATED);

    char dir_buf[PATHS_MAX_PATH];
    paths_status_t dir_st = paths_levels_dir_readable(&cfg, dir_buf, sizeof(dir_buf));
    assert_int_equal(dir_st, PATHS_TRUNCATED);

    rmdir(xdg_home);
}

/* =========================================================================
 * Test runner
 * ========================================================================= */

int main(void)
{
    const struct CMUnitTest tests[] = {
        /* Group 1: Init */
        cmocka_unit_test(test_init_no_home),
        cmocka_unit_test(test_init_empty_home),
        cmocka_unit_test(test_init_xdg_defaults),
        cmocka_unit_test(test_init_explicit_xdg),
        cmocka_unit_test(test_init_data_dirs_parsing),
        cmocka_unit_test(test_init_data_dirs_truncation),
        cmocka_unit_test(test_init_trailing_slash),
        cmocka_unit_test(test_init_legacy_env_vars),
        /* Group 2: Level files */
        cmocka_unit_test(test_level_legacy_override),
        cmocka_unit_test(test_reject_invalid_roots),
        cmocka_unit_test(test_long_search_list_keeps_complete_entries),
        cmocka_unit_test(test_checked_text),
        cmocka_unit_test(test_reject_asset_traversal),
        cmocka_unit_test(test_level_cwd_fallback),
        cmocka_unit_test(test_level_not_found),
        cmocka_unit_test(test_level_buffer_truncated),
        cmocka_unit_test(test_level_editor_data),
        cmocka_unit_test(test_level_demo_data),
        cmocka_unit_test(test_level_null_filename),
        /* Group 3: Sound files */
        cmocka_unit_test(test_sound_legacy_override),
        cmocka_unit_test(test_sound_cwd_fallback),
        cmocka_unit_test(test_sound_au_extension),
        cmocka_unit_test(test_sound_not_found),
        cmocka_unit_test(test_sound_null_name),
        /* Group 4: Score files */
        cmocka_unit_test(test_score_global_legacy_override),
        cmocka_unit_test(test_score_global_fhs_default),
        cmocka_unit_test(test_score_personal_xdg_default),
        cmocka_unit_test(test_score_personal_custom_xdg),
        cmocka_unit_test(test_score_global_env_real_lookup),
        /* Group 5: Save files */
        cmocka_unit_test(test_save_info_xdg_default),
        cmocka_unit_test(test_save_level_xdg_default),
        /* Group 6: Directory accessors */
        cmocka_unit_test(test_levels_dir_readable_legacy),
        cmocka_unit_test(test_levels_dir_readable_default),
        cmocka_unit_test(test_sounds_dir_readable_legacy),
        cmocka_unit_test(test_user_data_dir_default),
        cmocka_unit_test(test_user_data_dir_custom),
        /* Group 7: Install data dir + read/write directory accessors */
        cmocka_unit_test(test_install_data_dir_success),
        cmocka_unit_test(test_install_data_dir_not_found),
        cmocka_unit_test(test_install_data_dir_truncated),
        cmocka_unit_test(test_install_data_dir_null_args),
        cmocka_unit_test(test_levels_dir_readable_env_override),
        cmocka_unit_test(test_levels_dir_readable_install_fallback),
        cmocka_unit_test(test_levels_dir_readable_cwd_fallback),
        cmocka_unit_test(test_levels_dir_readable_truncated),
        cmocka_unit_test(test_levels_dir_readable_null_args),
        cmocka_unit_test(test_levels_dir_writable_env_override),
        cmocka_unit_test(test_levels_dir_writable_readonly_override),
        cmocka_unit_test(test_levels_dir_writable_xdg_data_home),
        cmocka_unit_test(test_levels_dir_writable_home_fallback),
        cmocka_unit_test(test_levels_dir_writable_truncated),
        cmocka_unit_test(test_levels_dir_writable_null_args),
        cmocka_unit_test(test_sounds_dir_readable_env_override),
        cmocka_unit_test(test_sounds_dir_readable_install_fallback),
        cmocka_unit_test(test_sounds_dir_readable_cwd_fallback),
        cmocka_unit_test(test_sounds_dir_readable_truncated),
        cmocka_unit_test(test_sounds_dir_readable_null_args),
        /* Group 8: Compiled install-prefix tier */
        cmocka_unit_test(test_install_prefix_resolves_level_and_dir),
        cmocka_unit_test(test_install_prefix_absent_not_found),
        cmocka_unit_test(test_install_prefix_precedence_xdg_wins),
        cmocka_unit_test(test_install_prefix_truncated_propagates),
    };

    return cmocka_run_group_tests(tests, NULL, NULL);
}

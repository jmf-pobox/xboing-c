/*
 * paths.c — XDG Base Directory path resolution.
 *
 * Pure C, no X11 or SDL2 dependency.  All functions write into
 * caller-provided buffers.  See include/paths.h for API docs.
 */

#define _GNU_SOURCE /* secure_getenv (AT_SECURE-aware env lookup) */

#include "paths.h"

#include <dirent.h> /* opendir/closedir for asset-dir readability check */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h> /* struct stat, stat() */
#include <unistd.h>   /* issetugid (macOS/BSD secure-env fallback) */

#include "checked_fs.h"
#include "checked_input.h"
#include "game_files.h"
#include "xboing_paths.h"

/* --- Internal helpers ----------------------------------------------------- */

/*
 * Preserve the path API's zero-on-success convention.
 */
static int safe_copy(char *dst, size_t dstsize, const char *src)
{
    return checked_path_copy(dst, dstsize, src) ? 0 : -1;
}

/*
 * Build a path from up to 4 segments: base/a/b/c.
 * base must be non-NULL.  Segments a, b, and c may be NULL (skipped).
 * Returns PATHS_OK or PATHS_TRUNCATED.
 */
static paths_status_t build_path(char *buf, size_t bufsize, const char *base, const char *a,
                                 const char *b, const char *c)
{
    if (!checked_path_copy(buf, bufsize, base))
        return PATHS_TRUNCATED;
    const char *parts[] = {a, b, c};
    size_t used = strlen(buf);
    for (size_t i = 0; i < 3; ++i)
    {
        if (!parts[i])
            continue;
        if (!safe_leaf(parts[i]))
            return PATHS_NOT_FOUND;
        if (bufsize - used < 2)
            return PATHS_TRUNCATED;
        buf[used++] = '/';
        if (!checked_path_copy(buf + used, bufsize - used, parts[i]))
            return PATHS_TRUNCATED;
        used += strlen(buf + used);
    }
    return PATHS_OK;
}

/* Return non-zero if the path exists (regular file or directory). */
static int file_exists(const char *path)
{
    struct stat st;
    return stat(path, &st) == 0;
}

/*
 * Strip a trailing slash from str in-place, unless str is "/" or empty.
 */
static void strip_trailing_slash(char *str)
{
    size_t len = strlen(str);
    if (len > 1 && str[len - 1] == '/')
        str[len - 1] = '\0';
}

/*
 * Parse a colon-separated string into the cfg->xdg_data_dirs array.
 * Stops at PATHS_MAX_DATA_DIRS entries.
 */
static void parse_data_dirs(paths_config_t *cfg, const char *dirs)
{
    cfg->xdg_data_dirs_count = 0;
    if (dirs == NULL || dirs[0] == '\0')
        return;

    /* A long or invalid entry must not hide the other complete roots. */
    while (*dirs && cfg->xdg_data_dirs_count < PATHS_MAX_DATA_DIRS)
    {
        char entry[PATHS_MAX_PATH];
        size_t len = strcspn(dirs, ":");
        const char *start = dirs;
        dirs += len;
        if (*dirs == ':')
            ++dirs;
        if (!len || len >= sizeof(entry))
            continue;
        memcpy(entry, start, len);
        entry[len] = '\0';
        char *dest = cfg->xdg_data_dirs[cfg->xdg_data_dirs_count];
        if (checked_path_copy(dest, PATHS_MAX_PATH, entry))
        {
            strip_trailing_slash(dest);
            cfg->xdg_data_dirs_count++;
        }
    }
}

/* --- Public API ----------------------------------------------------------- */

/*
 * AT_SECURE-aware lookup of XBOING_SCORE_FILE.
 *
 * XBOING_SCORE_FILE drives the elevated /var/games write path
 * (highscore_io_insert_global_atomic runs after sys_priv_elevate).
 * Honoring an attacker-controlled value from a setgid execution context
 * would let any local user redirect the elevated write to any file the
 * games group can touch.  We must return NULL under elevated privilege so
 * the binary falls back to the hard-coded /var/games/xboing/scores.dat.
 *
 * A getuid()/getgid() comparison cannot do this: sys_priv_init()
 * (game_main.c, before game_create) calls setegid(getgid()) at startup,
 * so by the time paths_init() runs egid already equals rgid even on a
 * setgid binary — the comparison would read "unprivileged" and honor the
 * attacker.  secure_getenv (glibc, AT_SECURE) and issetugid() (macOS/BSD)
 * read an exec-time taint flag that survives that egid drop, so both stay
 * correct.  The other env vars only affect read paths or the unelevated
 * personal write, so plain getenv is fine for those.
 */
static const char *secure_score_file_env(void)
{
#if defined(HAVE_SECURE_GETENV)
    return secure_getenv("XBOING_SCORE_FILE");
#elif defined(HAVE_ISSETUGID)
    return issetugid() ? NULL : getenv("XBOING_SCORE_FILE");
#else
#error "No AT_SECURE-equivalent env guard on this platform; refusing to weaken score-file security"
#endif
}

paths_status_t paths_init(paths_config_t *cfg)
{
    return paths_init_explicit(cfg, getenv("HOME"), getenv("XDG_DATA_HOME"),
                               getenv("XDG_CONFIG_HOME"), getenv("XDG_DATA_DIRS"),
                               getenv("XBOING_LEVELS_DIR"), getenv("XBOING_SOUND_DIR"),
                               secure_score_file_env());
}

static paths_status_t root_error(paths_config_t *cfg, const char *setting, const char *value)
{
    cfg->invalid_setting = setting;
    return strlen(value) >= PATHS_MAX_PATH ? PATHS_TRUNCATED : PATHS_INVALID;
}

paths_status_t paths_init_explicit(paths_config_t *cfg, const char *home, const char *xdg_data_home,
                                   const char *xdg_config_home, const char *xdg_data_dirs,
                                   const char *xboing_levels, const char *xboing_sounds,
                                   const char *xboing_scores)
{
    memset(cfg, 0, sizeof(*cfg));

    if (home == NULL || home[0] == '\0')
    {
        cfg->invalid_setting = "HOME";
        return PATHS_NO_HOME;
    }

    if (safe_copy(cfg->home, PATHS_MAX_PATH, home) != 0)
        return root_error(cfg, "HOME", home);
    strip_trailing_slash(cfg->home);

    /* XDG_DATA_HOME: default $HOME/.local/share */
    if (xdg_data_home != NULL && xdg_data_home[0] != '\0')
    {
        if (safe_copy(cfg->xdg_data_home, PATHS_MAX_PATH, xdg_data_home) != 0)
            return root_error(cfg, "XDG_DATA_HOME", xdg_data_home);
    }
    else
    {
        if (build_path(cfg->xdg_data_home, PATHS_MAX_PATH, cfg->home, ".local", "share", NULL) !=
            PATHS_OK)
            return PATHS_TRUNCATED;
    }
    strip_trailing_slash(cfg->xdg_data_home);

    /* XDG_CONFIG_HOME: default $HOME/.config */
    if (xdg_config_home != NULL && xdg_config_home[0] != '\0')
    {
        if (safe_copy(cfg->xdg_config_home, PATHS_MAX_PATH, xdg_config_home) != 0)
            return root_error(cfg, "XDG_CONFIG_HOME", xdg_config_home);
    }
    else
    {
        if (build_path(cfg->xdg_config_home, PATHS_MAX_PATH, cfg->home, ".config", NULL, NULL) !=
            PATHS_OK)
            return PATHS_TRUNCATED;
    }
    strip_trailing_slash(cfg->xdg_config_home);

    /* XDG_DATA_DIRS: default /usr/local/share:/usr/share */
    if (xdg_data_dirs != NULL && xdg_data_dirs[0] != '\0')
    {
        parse_data_dirs(cfg, xdg_data_dirs);
    }
    else
    {
        parse_data_dirs(cfg, "/usr/local/share:/usr/share");
    }

    /* Legacy env var overrides. */
    if (xboing_levels != NULL && xboing_levels[0] != '\0')
    {
        if (safe_copy(cfg->xboing_levels_dir, PATHS_MAX_PATH, xboing_levels) != 0)
            return root_error(cfg, "XBOING_LEVELS_DIR", xboing_levels);
        strip_trailing_slash(cfg->xboing_levels_dir);
    }
    if (xboing_sounds != NULL && xboing_sounds[0] != '\0')
    {
        if (safe_copy(cfg->xboing_sound_dir, PATHS_MAX_PATH, xboing_sounds) != 0)
            return root_error(cfg, "XBOING_SOUND_DIR", xboing_sounds);
        strip_trailing_slash(cfg->xboing_sound_dir);
    }
    if (xboing_scores != NULL && xboing_scores[0] != '\0')
    {
        if (safe_copy(cfg->xboing_score_file, PATHS_MAX_PATH, xboing_scores) != 0)
            return root_error(cfg, "XBOING_SCORE_FILE", xboing_scores);
    }

    if (safe_copy(cfg->install_data_dir, PATHS_MAX_PATH, XBOING_DATA_DIR) != 0)
        return root_error(cfg, "XBOING_DATA_DIR", XBOING_DATA_DIR);
    strip_trailing_slash(cfg->install_data_dir);

    return PATHS_OK;
}

/* --- Read-only asset resolution ------------------------------------------- */

/*
 * Try candidates in order for a read-only asset file.
 *
 * subdir is "levels" or "sounds".  filename is the leaf.
 * legacy_dir is the override env var value (empty = not set).
 */
static paths_status_t resolve_asset(const paths_config_t *cfg, const char *subdir,
                                    const char *filename, const char *legacy_dir, char *buf,
                                    size_t bufsize)
{
    if (!safe_leaf(filename))
        return PATHS_NOT_FOUND;

    paths_status_t st;

    /* 1. Legacy env var override. */
    if (legacy_dir[0] != '\0')
    {
        st = build_path(buf, bufsize, legacy_dir, filename, NULL, NULL);
        if (st == PATHS_TRUNCATED)
            return PATHS_TRUNCATED;
        if (file_exists(buf))
            return PATHS_OK;
    }

    /* 2. XDG_DATA_DIRS search. */
    for (int i = 0; i < cfg->xdg_data_dirs_count; i++)
    {
        st = build_path(buf, bufsize, cfg->xdg_data_dirs[i], "xboing", subdir, filename);
        if (st == PATHS_TRUNCATED)
            return PATHS_TRUNCATED;
        if (file_exists(buf))
            return PATHS_OK;
    }

    /* 3. XDG_DATA_HOME. */
    st = build_path(buf, bufsize, cfg->xdg_data_home, "xboing", subdir, filename);
    if (st == PATHS_TRUNCATED)
        return PATHS_TRUNCATED;
    if (file_exists(buf))
        return PATHS_OK;

    /* 4. Compiled install prefix.  Covers install locations absent from
     *    $XDG_DATA_DIRS — e.g. Homebrew's /opt/homebrew on Apple silicon.
     *    On Linux this is redundant with the /usr/share XDG_DATA_DIRS entry. */
    if (cfg->install_data_dir[0] != '\0')
    {
        st = build_path(buf, bufsize, cfg->install_data_dir, subdir, filename, NULL);
        if (st == PATHS_TRUNCATED)
            return PATHS_TRUNCATED;
        if (file_exists(buf))
            return PATHS_OK;
    }

    /* 5. CWD fallback (development mode). */
    st = build_path(buf, bufsize, subdir, filename, NULL, NULL);
    if (st == PATHS_TRUNCATED)
        return PATHS_TRUNCATED;
    if (file_exists(buf))
        return PATHS_OK;

    return PATHS_NOT_FOUND;
}

paths_status_t paths_level_file(const paths_config_t *cfg, const char *filename, char *buf,
                                size_t bufsize)
{
    return resolve_asset(cfg, "levels", filename, cfg->xboing_levels_dir, buf, bufsize);
}

paths_status_t paths_sound_file(const paths_config_t *cfg, const char *name, char *buf,
                                size_t bufsize)
{
    if (name == NULL || name[0] == '\0')
        return PATHS_NOT_FOUND;

    /* Append ".au" extension. */
    char filename[PATHS_MAX_PATH];
    int n = snprintf(filename, sizeof(filename), "%s.au", name);
    if (n < 0 || (size_t)n >= sizeof(filename))
        return PATHS_TRUNCATED;

    return resolve_asset(cfg, "sounds", filename, cfg->xboing_sound_dir, buf, bufsize);
}

/* --- Writable user state -------------------------------------------------- */

/*
 * Build a path under $XDG_DATA_HOME/xboing/<leaf>.
 */
static paths_status_t xdg_user_path(const paths_config_t *cfg, const char *leaf, char *buf,
                                    size_t bufsize)
{
    return build_path(buf, bufsize, cfg->xdg_data_home, "xboing", leaf, NULL);
}

paths_status_t paths_score_file_global(const paths_config_t *cfg, char *buf, size_t bufsize)
{
    /* XBOING_SCORE_FILE env var override for tests / sysadmin use. */
    if (cfg->xboing_score_file[0] != '\0')
    {
        if (safe_copy(buf, bufsize, cfg->xboing_score_file) != 0)
            return PATHS_TRUNCATED;
        return PATHS_OK;
    }

    /* FHS 11.5: shared game state lives under /var/games/<game>/.
     * The .deb postinst creates this directory as root:games 2755 and
     * seeds both scores.dat and its scores.dat.lock sidecar as
     * root:games 0664 — the 2755 dir is not group-writable, so the
     * setgid binary cannot create the lock at runtime; it must pre-exist.
     * The xboing binary is installed setgid games so writes by
     * submit_score (via highscore_io_insert_global_atomic) land here
     * without the file being world-writable. */
    if (safe_copy(buf, bufsize, "/var/games/xboing/" GAME_GLOBAL_SCORES) != 0)
        return PATHS_TRUNCATED;
    return PATHS_OK;
}

paths_status_t paths_score_file_personal(const paths_config_t *cfg, char *buf, size_t bufsize)
{
    return xdg_user_path(cfg, GAME_PERSONAL_SCORES, buf, bufsize);
}

paths_status_t paths_save_info(const paths_config_t *cfg, char *buf, size_t bufsize)
{
    /* 1. If a legacy file exists on disk, use it (migration compat). */
    paths_status_t st = build_path(buf, bufsize, cfg->home, GAME_LEGACY_INFO, NULL, NULL);
    if (st == PATHS_TRUNCATED)
        return PATHS_TRUNCATED;
    if (file_exists(buf))
        return PATHS_OK;

    /* 2. Default to XDG for new installs: XDG_DATA_HOME/xboing/save-info.dat */
    return xdg_user_path(cfg, GAME_SAVE_INFO, buf, bufsize);
}

paths_status_t paths_save_level(const paths_config_t *cfg, char *buf, size_t bufsize)
{
    /* 1. If a legacy file exists on disk, use it (migration compat). */
    paths_status_t st = build_path(buf, bufsize, cfg->home, GAME_LEGACY_LEVEL, NULL, NULL);
    if (st == PATHS_TRUNCATED)
        return PATHS_TRUNCATED;
    if (file_exists(buf))
        return PATHS_OK;

    /* 2. Default to XDG for new installs: XDG_DATA_HOME/xboing/save-level.dat */
    return xdg_user_path(cfg, GAME_SAVE_LEVEL, buf, bufsize);
}

/* --- Directory accessors -------------------------------------------------- */

/*
 * Shared read-only resolution chain: env override → XDG_DATA_DIRS install
 * lookup → cwd-relative dev default.
 *
 * NULL cfg/buf or zero bufsize defensively return PATHS_NOT_FOUND.
 */
static paths_status_t resolve_readable_dir(const paths_config_t *cfg, const char *subdir,
                                           const char *legacy_override, const char *cwd_default,
                                           char *buf, size_t bufsize)
{
    if (cfg == NULL || buf == NULL || bufsize == 0)
        return PATHS_NOT_FOUND;

    /* 1. Legacy env var override (XBOING_LEVELS_DIR / XBOING_SOUND_DIR). */
    if (legacy_override != NULL && legacy_override[0] != '\0')
    {
        if (safe_copy(buf, bufsize, legacy_override) != 0)
            return PATHS_TRUNCATED;
        return PATHS_OK;
    }

    /* 2. XDG_DATA_DIRS install lookup. */
    paths_status_t st = paths_install_data_dir(cfg, subdir, buf, bufsize);
    if (st == PATHS_OK || st == PATHS_TRUNCATED)
        return st;

    /* 3. Compiled install prefix — an additional read tier tried after the
     *    XDG_DATA_DIRS lookup (step 2) and before the cwd dev fallback
     *    (step 4), not a replacement for XDG.  Covers install locations
     *    absent from XDG_DATA_DIRS (see resolve_asset). */
    if (cfg->install_data_dir[0] != '\0')
    {
        char probe[PATHS_MAX_PATH];
        st = build_path(probe, sizeof(probe), cfg->install_data_dir, subdir, NULL, NULL);
        if (st == PATHS_TRUNCATED)
            return PATHS_TRUNCATED;
        DIR *d = checked_directory(probe);
        if (d != NULL)
        {
            closedir(d);
            return safe_copy(buf, bufsize, probe) == 0 ? PATHS_OK : PATHS_TRUNCATED;
        }
    }

    /* 4. CWD fallback — development mode (running from the source tree). */
    if (safe_copy(buf, bufsize, cwd_default) != 0)
        return PATHS_TRUNCATED;
    return PATHS_OK;
}

paths_status_t paths_levels_dir_readable(const paths_config_t *cfg, char *buf, size_t bufsize)
{
    if (cfg == NULL || buf == NULL || bufsize == 0)
        return PATHS_NOT_FOUND;
    return resolve_readable_dir(cfg, "levels", cfg->xboing_levels_dir, "levels", buf, bufsize);
}

paths_status_t paths_levels_dir_writable(const paths_config_t *cfg, char *buf, size_t bufsize)
{
    if (cfg == NULL || buf == NULL || bufsize == 0)
        return PATHS_NOT_FOUND;

    /* 1. Legacy env var override — user opts into 1996 single-dir contract,
     *    assumes write-permission responsibility. */
    if (cfg->xboing_levels_dir[0] != '\0')
    {
        if (safe_copy(buf, bufsize, cfg->xboing_levels_dir) != 0)
            return PATHS_TRUNCATED;
        return PATHS_OK;
    }

    /* 2. $XDG_DATA_HOME/xboing/levels — caller mkdir -p's it before writing.
     *    Does NOT need to exist on disk. */
    return build_path(buf, bufsize, cfg->xdg_data_home, "xboing", "levels", NULL);
}

paths_status_t paths_sounds_dir_readable(const paths_config_t *cfg, char *buf, size_t bufsize)
{
    if (cfg == NULL || buf == NULL || bufsize == 0)
        return PATHS_NOT_FOUND;
    return resolve_readable_dir(cfg, "sounds", cfg->xboing_sound_dir, "sounds", buf, bufsize);
}

paths_status_t paths_user_data_dir(const paths_config_t *cfg, char *buf, size_t bufsize)
{
    return build_path(buf, bufsize, cfg->xdg_data_home, "xboing", NULL, NULL);
}

paths_status_t paths_install_data_dir(const paths_config_t *cfg, const char *subdir, char *buf,
                                      size_t bufsize)
{
    if (cfg == NULL || !safe_leaf(subdir) || buf == NULL || bufsize == 0)
        return PATHS_NOT_FOUND;

    for (int i = 0; i < cfg->xdg_data_dirs_count; i++)
    {
        paths_status_t st = build_path(buf, bufsize, cfg->xdg_data_dirs[i], "xboing", subdir, NULL);
        if (st == PATHS_TRUNCATED)
            return PATHS_TRUNCATED;
        /* opendir() succeeds iff the path exists, is a directory, and the
         * process has read+execute permission on it — exactly the
         * condition every caller (texture cache, font loader, audio
         * scanner) needs.  stat()+S_ISDIR would let a perms-locked dir
         * through, then fail later in the subsystem's directory scan
         * with a worse error message. */
        DIR *d = checked_directory(buf);
        if (d != NULL)
        {
            closedir(d);
            return PATHS_OK;
        }
    }
    return PATHS_NOT_FOUND;
}

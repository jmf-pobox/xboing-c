/*
 * highscore_io.c — JSON-based high score file I/O.
 *
 * See highscore_io.h for module overview.
 */

#include "highscore_io.h"
#include "checked_fs.h"
#include "checked_input.h"
#include "private_file.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>

/* =========================================================================
 * Internal: text sanitisation
 * =========================================================================
 *
 * Strip C0 controls (0x00–0x1F), DEL (0x7F), and C1 controls (0x80–0x9F)
 * in-place.  Tabs and newlines are not in the player-name domain, so we
 * drop them too — names and master text are single-line UI strings.
 *
 * The shared global score file is written by one user and read/printed
 * by every other user (`xboing -scores`); without this filter, one
 * player can submit a nickname containing ANSI/OSC escapes that fire
 * in another player's terminal.  Apply on every storage and read
 * boundary so any in-memory entry is safe regardless of source.
 */
static void sanitize_text_inplace(char *s)
{
    if (!s)
    {
        return;
    }
    single_line_copy(s, strlen(s) + 1, s);
}

/* =========================================================================
 * Internal: JSON writing helpers
 * ========================================================================= */

/*
 * Write a JSON-escaped string to the file.  Escapes: \, ", and
 * control characters (< 0x20).
 */
static int write_json_string(FILE *fp, const char *s)
{
    if (fputc('"', fp) == EOF)
    {
        return -1;
    }
    for (; *s; s++)
    {
        unsigned char c = (unsigned char)*s;
        if (c == '\\' || c == '"')
        {
            if (fputc('\\', fp) == EOF || fputc((int)c, fp) == EOF)
            {
                return -1;
            }
        }
        else if (c < 0x20)
        {
            if (fprintf(fp, "\\u%04x", c) < 0)
            {
                return -1;
            }
        }
        else
        {
            if (fputc((int)c, fp) == EOF)
            {
                return -1;
            }
        }
    }
    if (fputc('"', fp) == EOF)
    {
        return -1;
    }
    return 0;
}

static int write_table_json(FILE *fp, const highscore_table_t *table)
{
    if (fprintf(fp, "{\n") < 0)
    {
        return -1;
    }
    if (fprintf(fp, "  \"version\": %d,\n", HIGHSCORE_IO_VERSION) < 0)
    {
        return -1;
    }

    if (fprintf(fp, "  \"master_name\": ") < 0)
    {
        return -1;
    }
    if (write_json_string(fp, table->master_name) < 0)
    {
        return -1;
    }
    if (fprintf(fp, ",\n") < 0)
    {
        return -1;
    }

    if (fprintf(fp, "  \"master_text\": ") < 0)
    {
        return -1;
    }
    if (write_json_string(fp, table->master_text) < 0)
    {
        return -1;
    }
    if (fprintf(fp, ",\n") < 0)
    {
        return -1;
    }

    if (fprintf(fp, "  \"entries\": [\n") < 0)
    {
        return -1;
    }

    for (int i = 0; i < HIGHSCORE_NUM_ENTRIES; i++)
    {
        const highscore_entry_t *e = &table->entries[i];
        if (fprintf(fp,
                    "    {\"score\": %lu, \"level\": %lu, "
                    "\"game_time\": %lu, \"timestamp\": %lu, "
                    "\"user_id\": %lu, \"name\": ",
                    e->score, e->level, e->game_time, e->timestamp, e->user_id) < 0)
        {
            return -1;
        }
        if (write_json_string(fp, e->name) < 0)
        {
            return -1;
        }
        if (i < HIGHSCORE_NUM_ENTRIES - 1)
        {
            if (fprintf(fp, "},\n") < 0)
            {
                return -1;
            }
        }
        else
        {
            if (fprintf(fp, "}\n") < 0)
            {
                return -1;
            }
        }
    }

    if (fprintf(fp, "  ]\n}\n") < 0)
    {
        return -1;
    }

    return 0;
}

/* =========================================================================
 * Internal: JSON reading helpers
 *
 * Minimal parser for the specific JSON format we write.  Not a
 * general-purpose JSON parser — only handles our known schema.
 * ========================================================================= */

/* Skip whitespace, return next char or EOF. */
static int skip_ws(FILE *fp)
{
    int c;
    while ((c = fgetc(fp)) != EOF)
    {
        if (c != ' ' && c != '\t' && c != '\n' && c != '\r')
        {
            return c;
        }
    }
    return EOF;
}

static int read_hex_quad(FILE *fp)
{
    int value = 0;
    for (int i = 0; i < 4; ++i)
    {
        int c = fgetc(fp);
        value *= 16;
        if (c >= '0' && c <= '9')
            value += c - '0';
        else if (c >= 'a' && c <= 'f')
            value += c - 'a' + 10;
        else if (c >= 'A' && c <= 'F')
            value += c - 'A' + 10;
        else
            return -1;
    }
    return value;
}

/* JSON escapes encode UTF-16 units. Decode to UTF-8 without modifying keys. */
static int read_unicode_escape(FILE *fp, char bytes[4])
{
    int value = read_hex_quad(fp);
    if (value < 0 || (value >= 0xdc00 && value <= 0xdfff))
        return -1;
    if (value >= 0xd800 && value <= 0xdbff)
    {
        if (fgetc(fp) != '\\' || fgetc(fp) != 'u')
            return -1;
        int low = read_hex_quad(fp);
        if (low < 0xdc00 || low > 0xdfff)
            return -1;
        value = 0x10000 + (value - 0xd800) * 1024 + (low - 0xdc00);
    }
    int width = value < 0x80 ? 1 : (value < 0x800 ? 2 : (value < 0x10000 ? 3 : 4));
    const int prefix[] = {0, 0, 0xc0, 0xe0, 0xf0};
    for (int i = width - 1; i > 0; --i)
    {
        bytes[i] = (char)(0x80 | (value & 0x3f));
        value >>= 6;
    }
    bytes[0] = (char)(prefix[width] | value);
    return width;
}

/* Read a JSON string (after opening '"'). Returns length or -1. */
static int read_json_string(FILE *fp, char *buf, int buf_size)
{
    int len = 0;
    int c;

    while ((c = fgetc(fp)) != EOF)
    {
        if (c == '"')
        {
            if (len < buf_size)
            {
                buf[len] = '\0';
            }
            else if (buf_size > 0)
            {
                buf[buf_size - 1] = '\0';
            }
            return len;
        }
        if (c == '\\')
        {
            c = fgetc(fp);
            if (c == EOF)
            {
                return -1;
            }
            if (c == 'u')
            {
                char bytes[4] = {0};
                int width = read_unicode_escape(fp, bytes);
                if (width < 0)
                    return -1;
                if (width >= buf_size - len)
                    buf_size = len + 1;
                else
                {
                    memcpy(buf + len, bytes, (size_t)width);
                    len += width;
                }
                continue;
            }
            const char escapes[] = "bfnrt\"\\/";
            const char *match = strchr(escapes, c);
            if (c == 0 || !match)
                return -1;
            c = "\b\f\n\r\t\"\\/"[match - escapes];
        }
        if (len < buf_size - 1)
        {
            buf[len++] = (char)c;
        }
    }
    return -1; /* unterminated string */
}

/* A decoded NUL must never make an unknown key match a known prefix. */
static int read_json_key(FILE *fp, char *key, int capacity)
{
    int length = read_json_string(fp, key, capacity);
    if (length >= 0 && memchr(key, '\0', (size_t)length))
        key[0] = '\0';
    return length;
}

static bool read_display_text(FILE *fp, char *text)
{
    int length = read_json_string(fp, text, HIGHSCORE_NAME_LEN);
    if (length < 0)
        return false;
    /* Treat embedded NUL like any other control, keeping the suffix. */
    int used = 0;
    for (int i = 0; i < length; ++i)
        if (text[i] != '\0')
            text[used++] = text[i];
    text[used] = '\0';
    sanitize_text_inplace(text);
    return true;
}

/* Read unsigned long after skipping to digits. Returns 0 on error. */
static unsigned long read_ulong(FILE *fp)
{
    unsigned long val = 0;
    int c = skip_ws(fp);
    if (c == EOF)
    {
        return 0;
    }

    /* Handle digits. */
    while (c >= '0' && c <= '9')
    {
        val = val * 10 + (unsigned long)(c - '0');
        c = fgetc(fp);
    }

    /* Put back the non-digit char. */
    if (c != EOF)
    {
        ungetc(c, fp);
    }
    return val;
}

/* Skip to the next ':' (value separator). Returns 0 on success. */
static int skip_to_colon(FILE *fp)
{
    int c;
    while ((c = fgetc(fp)) != EOF)
    {
        if (c == ':')
        {
            return 0;
        }
    }
    return -1;
}

/* Skip to the next occurrence of ch. Returns 0 on success. */
static int skip_to(FILE *fp, int ch)
{
    int c;
    while ((c = fgetc(fp)) != EOF)
    {
        if (c == ch)
        {
            return 0;
        }
    }
    return -1;
}

static int read_table_json(FILE *fp, highscore_table_t *table)
{
    char key[64];
    int c;
    int version = -1;

    /* Expect opening '{'. */
    c = skip_ws(fp);
    if (c != '{')
    {
        return -1;
    }

    /* Read top-level key-value pairs. */
    for (;;)
    {
        c = skip_ws(fp);
        if (c == '}')
        {
            break;
        }
        if (c == ',')
        {
            c = skip_ws(fp);
        }
        if (c == '}')
        {
            break;
        }
        if (c != '"')
        {
            return -1;
        }

        if (read_json_key(fp, key, (int)sizeof(key)) < 0)
        {
            return -1;
        }
        if (skip_to_colon(fp) < 0)
        {
            return -1;
        }

        if (strcmp(key, "version") == 0)
        {
            /* Refuse unsupported files before reading version-specific fields. */
            if (read_ulong(fp) != HIGHSCORE_IO_VERSION)
                return -2;
            version = HIGHSCORE_IO_VERSION;
        }
        else if (strcmp(key, "master_name") == 0)
        {
            c = skip_ws(fp);
            if (c != '"')
            {
                return -1;
            }
            if (!read_display_text(fp, table->master_name))
                return -1;
        }
        else if (strcmp(key, "master_text") == 0)
        {
            c = skip_ws(fp);
            if (c != '"')
            {
                return -1;
            }
            if (!read_display_text(fp, table->master_text))
                return -1;
        }
        else if (strcmp(key, "entries") == 0)
        {
            /* Expect '['. */
            c = skip_ws(fp);
            if (c != '[')
            {
                return -1;
            }

            int array_closed = 0;
            for (int i = 0; i < HIGHSCORE_NUM_ENTRIES; i++)
            {
                c = skip_ws(fp);
                if (c == ']')
                {
                    array_closed = 1;
                    break;
                }
                if (c == ',')
                {
                    c = skip_ws(fp);
                }
                if (c == ']')
                {
                    array_closed = 1;
                    break;
                }
                if (c != '{')
                {
                    return -1;
                }

                highscore_entry_t *e = &table->entries[i];

                /* Read entry key-value pairs. */
                for (;;)
                {
                    c = skip_ws(fp);
                    if (c == '}')
                    {
                        break;
                    }
                    if (c == ',')
                    {
                        c = skip_ws(fp);
                    }
                    if (c == '}')
                    {
                        break;
                    }
                    if (c != '"')
                    {
                        return -1;
                    }

                    char ekey[32];
                    if (read_json_key(fp, ekey, (int)sizeof(ekey)) < 0)
                    {
                        return -1;
                    }
                    if (skip_to_colon(fp) < 0)
                    {
                        return -1;
                    }

                    if (strcmp(ekey, "score") == 0)
                    {
                        e->score = read_ulong(fp);
                    }
                    else if (strcmp(ekey, "level") == 0)
                    {
                        e->level = read_ulong(fp);
                    }
                    else if (strcmp(ekey, "game_time") == 0)
                    {
                        e->game_time = read_ulong(fp);
                    }
                    else if (strcmp(ekey, "timestamp") == 0)
                    {
                        e->timestamp = read_ulong(fp);
                    }
                    else if (strcmp(ekey, "user_id") == 0)
                    {
                        e->user_id = read_ulong(fp);
                    }
                    else if (strcmp(ekey, "name") == 0)
                    {
                        c = skip_ws(fp);
                        if (c != '"')
                        {
                            return -1;
                        }
                        if (!read_display_text(fp, e->name))
                            return -1;
                    }
                    else
                    {
                        /* Unknown key — skip to next , or }. */
                        if (skip_to(fp, ',') < 0)
                        {
                            return -1;
                        }
                    }
                }
            }

            /* Skip to end of array only if the inner loop hit the
             * NUM_ENTRIES cap before seeing `]` — otherwise the inner
             * loop already consumed the closing bracket and another
             * skip_ws here would eat the surrounding `}` or trailing
             * key, silently destroying the parse for empty-array files. */
            if (!array_closed)
            {
                c = skip_ws(fp);
                if (c != ']')
                {
                    /* Consume remaining entries (if > NUM_ENTRIES). */
                    while (c != ']' && c != EOF)
                    {
                        c = fgetc(fp);
                    }
                }
            }
        }
        else
        {
            /* Unknown top-level key — skip to next , or }. */
            /* Simple approach: skip to next comma or brace. */
            int depth = 0;
            for (;;)
            {
                c = fgetc(fp);
                if (c == EOF)
                {
                    return -1;
                }
                if (c == '{' || c == '[')
                {
                    depth++;
                }
                if (c == '}' || c == ']')
                {
                    if (depth == 0)
                    {
                        ungetc(c, fp);
                        break;
                    }
                    depth--;
                }
                if (c == ',' && depth == 0)
                {
                    break;
                }
            }
        }
    }

    if (version != HIGHSCORE_IO_VERSION)
    {
        return -2; /* version mismatch */
    }

    return 0;
}

/* =========================================================================
 * Public API: I/O
 * ========================================================================= */

highscore_io_result_t highscore_io_read(const char *path, highscore_table_t *table)
{
    if (!path || !table)
    {
        return HIGHSCORE_IO_ERR_NULL;
    }

    highscore_io_init_table(table);

    FILE *fp = checked_regular_read(path);
    if (!fp)
    {
        return HIGHSCORE_IO_ERR_OPEN;
    }

    int result = read_table_json(fp, table);
    fclose(fp);

    if (result == -2)
    {
        highscore_io_init_table(table);
        return HIGHSCORE_IO_ERR_VERSION;
    }
    if (result < 0)
    {
        highscore_io_init_table(table);
        return HIGHSCORE_IO_ERR_READ;
    }

    return HIGHSCORE_IO_OK;
}

highscore_io_result_t highscore_io_write(const char *path, const highscore_table_t *table)
{
    if (!path || !table)
    {
        return HIGHSCORE_IO_ERR_NULL;
    }

    /* Only personal scores use rename. Global scores retain the root:games inode. */
    private_file_t file;
    FILE *fp = private_file_open(&file, path);
    if (!fp)
    {
        return HIGHSCORE_IO_ERR_OPEN;
    }

    /* Sort a copy before writing. */
    highscore_table_t sorted = *table;
    highscore_io_sort(&sorted);

    private_result_t result = private_file_finish(&file, fp, write_table_json(fp, &sorted));
    if (result == PRIVATE_WRITE_ERROR)
        return HIGHSCORE_IO_ERR_WRITE;
    return result == PRIVATE_OK ? HIGHSCORE_IO_OK : HIGHSCORE_IO_ERR_RENAME;
}

/*
 * In-place writer for the global score file.  Used by
 * highscore_io_insert_global_atomic to preserve the postinst-set
 * root:games inode ownership.  The temp+rename pattern in
 * highscore_io_write would otherwise create a new player-owned
 * inode, after which the player could edit the global leaderboard
 * directly outside the locked dedup path.
 *
 * Opens existing file only (no O_CREAT).  O_NOFOLLOW refuses
 * symlinks at the leaf.  ftruncates to 0 then writes the JSON.
 * Not crash-atomic against a half-write — but the caller holds
 * flock(LOCK_EX), so concurrent writers can't observe a torn
 * file. A nonempty corrupt file requires recovery (ADR-083).
 */
static highscore_io_result_t write_table_inplace(FILE *fp, const highscore_table_t *table)
{
    if (fseek(fp, 0, SEEK_SET) != 0 || ftruncate(fileno(fp), 0) != 0)
        return HIGHSCORE_IO_ERR_WRITE;
    highscore_table_t sorted = *table;
    highscore_io_sort(&sorted);
    if (write_table_json(fp, &sorted) < 0 || fflush(fp) != 0 || fsync(fileno(fp)) != 0)
        return HIGHSCORE_IO_ERR_WRITE;
    return HIGHSCORE_IO_OK;
}

/* =========================================================================
 * Public API: Score management
 * ========================================================================= */

void highscore_io_sort(highscore_table_t *table)
{
    if (!table)
    {
        return;
    }

    /* Bubble sort (10 entries — not worth a fancier algorithm). */
    for (int i = 0; i < HIGHSCORE_NUM_ENTRIES - 1; i++)
    {
        for (int j = HIGHSCORE_NUM_ENTRIES - 1; j > i; j--)
        {
            if (table->entries[j].score > table->entries[j - 1].score)
            {
                highscore_entry_t tmp = table->entries[j - 1];
                table->entries[j - 1] = table->entries[j];
                table->entries[j] = tmp;
            }
        }
    }
}

/* =========================================================================
 * Global atomic insert — read-modify-write under flock with uid dedup.
 * ========================================================================= */

static highscore_io_result_t update_locked(FILE *fp, unsigned long score, unsigned long level,
                                           unsigned long game_time, unsigned long timestamp,
                                           unsigned long user_id, const char *name,
                                           const char *master_text);

highscore_io_result_t
highscore_io_insert_global_atomic(const char *path, unsigned long score, unsigned long level,
                                  unsigned long game_time, unsigned long timestamp,
                                  unsigned long user_id, const char *name, const char *master_text)
{
    if (!path || !name)
    {
        return HIGHSCORE_IO_ERR_NULL;
    }

    /* Do NOT ensure_parent_dir here.  The global score directory is
     * provisioned by debian/xboing.postinst as `root:games` mode 2755;
     * creating it on the fly as the calling user would land on mode
     * 0755 owned by user:user-primary-group, breaking the trust model
     * and locking out other users from a leaderboard the package
     * promised to keep shared.  Surface the missing directory as an
     * OPEN error instead — sysadmin can fix the install. */
    char leaf[1024];
    int parent = checked_parent(path, leaf, sizeof(leaf), false);
    if (parent < 0)
        return HIGHSCORE_IO_ERR_OPEN;

    /* Lock file lives next to the table file.  flock(LOCK_EX)
     * serializes concurrent writers (multiple users finishing games
     * at the same time).  O_NOFOLLOW is defense-in-depth: the
     * production deployment provisions /var/games/xboing as 2755
     * (root:games, NOT group-writable) so games-group members
     * cannot create or replace files inside it, but a misconfigured
     * install or a test/dev path could still leave the directory
     * writable.  O_NOFOLLOW refuses to open a symlink at the leaf
     * in either case. */
    char lock_path[sizeof(leaf) + sizeof(".lock")];
    size_t length = strlen(leaf);
    memcpy(lock_path, leaf, length);
    memcpy(lock_path + length, ".lock", sizeof(".lock"));

    /* O_RDONLY suffices for flock — we never write to the lock file,
     * only acquire/release the lock on its fd.  Opening O_RDWR would
     * require group-write permission on the lock file at open time;
     * if a non-postinst path created the file under an umask of 0022
     * (giving 0644 rather than 0664), a second user could no longer
     * acquire the lock.  Read-only open avoids that umask trap. */
    const int flags = O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC;
    int lock_fd = openat(parent, lock_path, O_CREAT | O_RDONLY | flags, 0660);
    if (lock_fd < 0)
    {
        close(parent);
        return HIGHSCORE_IO_ERR_OPEN;
    }
    struct stat st;
    if (fstat(lock_fd, &st) != 0 || !S_ISREG(st.st_mode) || flock(lock_fd, LOCK_EX) != 0)
    {
        close(lock_fd);
        close(parent);
        return HIGHSCORE_IO_ERR_OPEN;
    }

    /* Keep the same table inode from the locked read through the final flush. */
    FILE *fp = checked_regular_at(parent, leaf, CHECKED_UPDATE);
    close(parent);
    highscore_io_result_t result = HIGHSCORE_IO_ERR_OPEN;
    if (fp)
    {
        result = update_locked(fp, score, level, game_time, timestamp, user_id, name, master_text);
        if (fclose(fp) != 0 && result == HIGHSCORE_IO_OK)
            result = HIGHSCORE_IO_ERR_WRITE;
    }
    flock(lock_fd, LOCK_UN);
    close(lock_fd);
    if (result == HIGHSCORE_IO_ERR_VERSION)
    {
        fputs("xboing: global high score file ", stderr);
        print_single_line(stderr, path);
        fputs(" has unsupported version; refusing to overwrite\n", stderr);
    }
    return result;
}

static highscore_io_result_t update_locked(FILE *fp, unsigned long score, unsigned long level,
                                           unsigned long game_time, unsigned long timestamp,
                                           unsigned long user_id, const char *name,
                                           const char *master_text)
{
    highscore_table_t table;
    highscore_io_init_table(&table);
    int rd = read_table_json(fp, &table);
    if (ferror(fp))
        return HIGHSCORE_IO_ERR_READ;
    if (rd == -2)
        return HIGHSCORE_IO_ERR_VERSION;
    if (rd < 0)
    {
        /* Debian seeds a versioned JSON table. Only an empty file can be
         * initialized after a parse failure, which may precede the version. */
        struct stat st;
        if (fstat(fileno(fp), &st) != 0 || st.st_size != 0)
            return HIGHSCORE_IO_ERR_READ;
    }

    /* Per-uid dedup (original/highscore.c:721-737).  If this user
     * already has an entry, keep whichever score is higher.  Walking
     * the array is fine — HIGHSCORE_NUM_ENTRIES is 10.
     *
     * Original assumes one entry per uid as an invariant.  A
     * hand-edited file can violate it.  Be defensive: find the
     * highest existing score for our uid, gate on it, then remove
     * EVERY entry for our uid before the standard rank insert.  Net
     * effect: post-insert the table holds exactly one entry per uid
     * regardless of pre-existing duplicates. */
    unsigned long existing_best = 0;
    int existing_count = 0;
    for (int i = 0; i < HIGHSCORE_NUM_ENTRIES; i++)
    {
        if (table.entries[i].user_id == user_id && table.entries[i].score > 0)
        {
            existing_count++;
            if (table.entries[i].score > existing_best)
            {
                existing_best = table.entries[i].score;
            }
        }
    }
    if (existing_count > 0 && score <= existing_best)
    {
        return HIGHSCORE_IO_ERR_NOT_RANKED;
    }
    if (existing_count > 0)
    {
        /* Compact: copy non-our-uid entries, zero-fill the tail. */
        highscore_entry_t kept[HIGHSCORE_NUM_ENTRIES];
        memset(kept, 0, sizeof(kept));
        int n = 0;
        for (int i = 0; i < HIGHSCORE_NUM_ENTRIES; i++)
        {
            if (table.entries[i].user_id != user_id)
            {
                kept[n++] = table.entries[i];
            }
        }
        memcpy(table.entries, kept, sizeof(table.entries));
    }

    /* Standard rank insert via the shared predictor (strict > —
     * original/highscore.c:743; ties do NOT displace).  Same slot scan as
     * the personal insert and the display-side prediction.  Note the
     * per-uid dedup above runs BEFORE this scan, so a prediction made
     * against the pre-dedup table (e.g. the bonus interstitial) can still
     * differ from the slot chosen here for a user who already holds an
     * entry — the scan agrees; the dedup is the extra global-only step.
     * (highscore_io_get_ranking keeps >= for current-standing queries —
     * original/highscore.c:633 — a deliberately different semantic.) */
    int rank = highscore_io_predict_rank(&table, score) - 1;
    if (rank < 0)
    {
        return HIGHSCORE_IO_ERR_NOT_RANKED;
    }
    for (int i = HIGHSCORE_NUM_ENTRIES - 1; i > rank; i--)
    {
        table.entries[i] = table.entries[i - 1];
    }
    highscore_entry_t *e = &table.entries[rank];
    e->score = score;
    e->level = level;
    e->game_time = game_time;
    e->timestamp = timestamp;
    e->user_id = user_id;
    strncpy(e->name, name, HIGHSCORE_NAME_LEN - 1);
    e->name[HIGHSCORE_NAME_LEN - 1] = '\0';
    sanitize_text_inplace(e->name);

    /* New boing master — update master_name and master_text together
     * so they always describe the same person.  Original writes both
     * unconditionally at i==0 (highscore.c:744 ShiftScoresDown sets
     * name, :749 SetBoingMasterText sets text); the caller may pass
     * NULL/empty for master_text on a cancelled wisdom dialog, in
     * which case we use the default placeholder rather than leave the
     * previous master's quote attached to a new name. */
    if (rank == 0)
    {
        strncpy(table.master_name, name, HIGHSCORE_NAME_LEN - 1);
        table.master_name[HIGHSCORE_NAME_LEN - 1] = '\0';
        sanitize_text_inplace(table.master_name);
        const char *text =
            (master_text && master_text[0] != '\0') ? master_text : "Anyone play this game?";
        strncpy(table.master_text, text, HIGHSCORE_NAME_LEN - 1);
        table.master_text[HIGHSCORE_NAME_LEN - 1] = '\0';
        sanitize_text_inplace(table.master_text);
    }

    /* Use in-place write rather than temp+rename: the latter would
     * change the inode and leave the global file owned by the calling
     * user, after which they could edit the leaderboard directly.
     * See write_table_inplace's docstring and ADR-041. */
    return write_table_inplace(fp, &table);
}

highscore_io_result_t highscore_io_insert(highscore_table_t *table, unsigned long score,
                                          unsigned long level, unsigned long game_time,
                                          unsigned long timestamp, const char *name)
{
    if (!table || !name)
    {
        return HIGHSCORE_IO_ERR_NULL;
    }

    /* Find the insertion slot via the shared predictor so the displayed
     * placement prediction and the real insert never diverge.  predict_rank
     * is 1-based (or -1); convert to a 0-based slot index. */
    int rank = highscore_io_predict_rank(table, score) - 1;
    if (rank < 0)
    {
        return HIGHSCORE_IO_ERR_NOT_RANKED;
    }

    /* Shift entries down from the bottom. */
    for (int i = HIGHSCORE_NUM_ENTRIES - 1; i > rank; i--)
    {
        table->entries[i] = table->entries[i - 1];
    }

    /* Insert the new entry. */
    highscore_entry_t *e = &table->entries[rank];
    e->score = score;
    e->level = level;
    e->game_time = game_time;
    e->timestamp = timestamp;
    e->user_id = 0; /* personal-table entries don't track uid */
    strncpy(e->name, name, HIGHSCORE_NAME_LEN - 1);
    e->name[HIGHSCORE_NAME_LEN - 1] = '\0';
    sanitize_text_inplace(e->name);

    /* Update master if this is the new #1. */
    if (rank == 0)
    {
        strncpy(table->master_name, name, HIGHSCORE_NAME_LEN - 1);
        table->master_name[HIGHSCORE_NAME_LEN - 1] = '\0';
        sanitize_text_inplace(table->master_name);
    }

    return HIGHSCORE_IO_OK;
}

int highscore_io_predict_rank(const highscore_table_t *table, unsigned long score)
{
    if (!table)
    {
        return -1;
    }

    /* Strict > matches the insert slot scan (original/highscore.c:777):
     * a tie does not displace, so an equal score lands behind the entry.
     * highscore_io_insert calls this, guaranteeing the two agree. */
    for (int i = 0; i < HIGHSCORE_NUM_ENTRIES; i++)
    {
        if (score > table->entries[i].score)
        {
            return i + 1; /* 1-based rank */
        }
    }

    return -1;
}

int highscore_io_get_ranking(const highscore_table_t *table, unsigned long score)
{
    if (!table)
    {
        return -1;
    }

    for (int i = 0; i < HIGHSCORE_NUM_ENTRIES; i++)
    {
        /* Match original/highscore.c:633 — ties rank ahead. */
        if (score >= table->entries[i].score)
        {
            return i + 1; /* 1-based rank */
        }
    }

    return -1;
}

int highscore_io_would_be_global_master(const highscore_table_t *table, unsigned long score,
                                        unsigned long user_id)
{
    if (!table)
    {
        return 0;
    }

    /* Per-uid dedup: the locked insert returns NOT_RANKED whenever
     * new_score <= MAX(our existing scores).  Walk every entry rather
     * than breaking at the first match — a hand-edited file may carry
     * duplicates, and the insert dedups against the highest of them. */
    unsigned long existing_best = 0;
    for (int i = 0; i < HIGHSCORE_NUM_ENTRIES; i++)
    {
        if (table->entries[i].user_id == user_id && table->entries[i].score > existing_best)
        {
            existing_best = table->entries[i].score;
        }
    }
    if (existing_best > 0 && score <= existing_best)
    {
        return 0;
    }

    /* Find the top score from users other than us.  The atomic insert
     * uses strict > (matching original/highscore.c:743), so we must
     * strictly beat top_other to land at rank 0. */
    unsigned long top_other = 0;
    for (int i = 0; i < HIGHSCORE_NUM_ENTRIES; i++)
    {
        if (table->entries[i].user_id == user_id)
        {
            continue;
        }
        if (table->entries[i].score > top_other)
        {
            top_other = table->entries[i].score;
        }
    }
    return score > top_other ? 1 : 0;
}

/* =========================================================================
 * Public API: Initialization
 * ========================================================================= */

void highscore_io_init_table(highscore_table_t *table)
{
    if (!table)
    {
        return;
    }

    memset(table, 0, sizeof(*table));
    strncpy(table->master_text, "Anyone play this game?", HIGHSCORE_NAME_LEN - 1);
}

int highscore_io_count(const highscore_table_t *table)
{
    if (!table)
    {
        return 0;
    }

    int count = 0;
    for (int i = 0; i < HIGHSCORE_NUM_ENTRIES; i++)
    {
        if (table->entries[i].score > 0)
        {
            count++;
        }
    }
    return count;
}

#define _GNU_SOURCE
#include "checked_fs.h"
#include "checked_input.h"
#include "game_files.h"
#include "level_system.h"

#include <errno.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

/* Pin each parent before looking up the next component. sys_priv_init drops
 * the games group before game_create, so even a setgid install can follow a
 * linked HOME. Only the shared score update restores that group temporarily.
 * packaging/apt/test-platforms.sh checks both paths on the installed binary. */
static int walk_directory(char *path, bool create)
{
    int flags = O_DIRECTORY | O_CLOEXEC;
    /* Linux provides O_PATH; macOS provides O_SEARCH. O_RDONLY would
     * incorrectly require listing permission on every ancestor. */
#if defined(O_PATH)
    flags |= O_PATH;
#elif defined(O_SEARCH)
    flags |= O_SEARCH;
#else
#error "XBoing requires O_PATH or O_SEARCH for search-only directory access"
#endif
    if (getegid() != getgid() || geteuid() != getuid())
        flags |= O_NOFOLLOW;
    int fd = open(path[0] == '/' ? "/" : ".", flags);
    char *cursor = NULL;
    for (char *part = strtok_r(path, "/", &cursor); fd >= 0 && part;
         part = strtok_r(NULL, "/", &cursor))
    {
        if (strcmp(part, ".") == 0)
            continue;
        int next = openat(fd, part, flags);
        if (next < 0 && create && errno == ENOENT &&
            (mkdirat(fd, part, 0700) == 0 || errno == EEXIST))
            next = openat(fd, part, flags | O_NOFOLLOW);
        close(fd);
        fd = next;
    }
    return fd;
}

int checked_parent(const char *path, char *leaf, size_t size, bool create)
{
    char copy[1024];
    if (!checked_path_copy(copy, sizeof(copy), path))
        return -1;
    char *slash = strrchr(copy, '/');
    const char *name = slash ? slash + 1 : copy;
    /* The entire path, including this final component, was validated above. */
    size_t length = strlen(name);
    if (!safe_leaf(name) || length >= size)
        return -1;
    memcpy(leaf, name, length + 1);
    if (slash)
        slash[slash == copy ? 1 : 0] = '\0';
    else
        copy[0] = '\0';
    return walk_directory(copy, create);
}

static DIR *directory_stream(int parent)
{
    int fd = openat(parent, ".", O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    if (fd < 0)
        return NULL;
    DIR *stream = fdopendir(fd);
    if (!stream)
        close(fd);
    return stream;
}

DIR *checked_directory(const char *path)
{
    char copy[1024];
    if (!checked_path_copy(copy, sizeof(copy), path))
        return NULL;
    int parent = walk_directory(copy, false);
    if (parent < 0)
        return NULL;
    DIR *stream = directory_stream(parent);
    close(parent);
    return stream;
}

/* Standard names need only search permission and use the filesystem's own
 * case and normalization rules. Other names must come from the directory. */
static int open_existing_entry(int parent, const char *leaf, int flags)
{
    static const char *const standard[] = {
        GAME_CONFIG_FILE, GAME_PERSONAL_SCORES, GAME_GLOBAL_SCORES, GAME_SAVE_INFO, GAME_SAVE_LEVEL,
        GAME_LEGACY_INFO, GAME_LEGACY_LEVEL,    GAME_EDITOR_FILE,   GAME_DEMO_FILE,
    };
    for (size_t i = 0; i < sizeof(standard) / sizeof(*standard); ++i)
        if (strcmp(leaf, standard[i]) == 0)
            return openat(parent, standard[i], flags);
    if (strncmp(leaf, "level", 5) == 0)
    {
        char level[32];
        for (int i = 1; i <= LEVEL_MAX_NUM; ++i)
        {
            snprintf(level, sizeof(level), GAME_LEVEL_FORMAT, i);
            if (strcmp(level, leaf) == 0)
                return openat(parent, level, flags);
        }
    }
    DIR *entries = directory_stream(parent);
    if (!entries)
        return -1;
    int fd = -1;
    const struct dirent *entry;
    while ((entry = readdir(entries)) != NULL)
    {
        if (strcmp(entry->d_name, leaf) == 0)
        {
            fd = openat(parent, entry->d_name, flags);
            break;
        }
    }
    closedir(entries);
    return fd;
}

FILE *checked_regular_at(int parent, const char *leaf, checked_access_t access_mode)
{
    if (!safe_leaf(leaf))
        return NULL;
    bool update = access_mode != CHECKED_READ;
    bool no_links = update || getegid() != getgid() || geteuid() != getuid();
    struct stat before, after;
    if (fstatat(parent, leaf, &before, no_links ? AT_SYMLINK_NOFOLLOW : 0) != 0 ||
        !S_ISREG(before.st_mode) || (update && before.st_nlink != 1))
        return NULL;

    /* Recheck the opened object before any I/O. A concurrent replacement
     * must not redirect a validated read or a locked score update. */
    int flags = O_NONBLOCK | O_CLOEXEC;
    const char *mode = "r";
    if (access_mode == CHECKED_WRITE)
    {
        flags |= O_WRONLY;
        mode = "w";
    }
    else if (access_mode == CHECKED_UPDATE)
    {
        flags |= O_RDWR;
        mode = "r+";
    }
    else
        flags |= O_RDONLY;
    if (no_links)
        flags |= O_NOFOLLOW;
    int fd = open_existing_entry(parent, leaf, flags);
    if (fd < 0)
        return NULL;
    FILE *fp = NULL;
    if (fstat(fd, &after) == 0 && S_ISREG(after.st_mode) && before.st_dev == after.st_dev &&
        before.st_ino == after.st_ino && (!update || after.st_nlink == 1))
        fp = fdopen(fd, mode);
    if (!fp)
        close(fd);
    return fp;
}

FILE *checked_regular_read(const char *path)
{
    char name[1024];
    int parent = checked_parent(path, name, sizeof(name), false);
    if (parent < 0)
        return NULL;
    FILE *fp = checked_regular_at(parent, name, CHECKED_READ);
    close(parent);
    return fp;
}

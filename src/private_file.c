/* Create private files next to their destinations so rename stays atomic. */
#include "private_file.h"
#include "checked_input.h"

#include <errno.h>
#include <fcntl.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

FILE *private_file_read(const char *path)
{
    char checked[1024];
    if (!checked_path_copy(checked, sizeof(checked), path))
        return NULL;
    /* A player's own config and save files can be links. Never follow a
     * final link when reading under the shared leaderboard's privileges. */
    int flags = O_RDONLY | O_NONBLOCK;
    if (getegid() != getgid() || geteuid() != getuid())
        flags |= O_NOFOLLOW;
    int fd = open(checked, flags);
    if (fd < 0)
        return NULL;
    struct stat st;
    FILE *fp = NULL;
    if (fstat(fd, &st) == 0 && S_ISREG(st.st_mode))
        fp = fdopen(fd, "r");
    if (!fp)
        close(fd);
    return fp;
}

FILE *private_file_open(private_file_t *file, const char *path)
{
    if (!checked_path_copy(file->destination, sizeof(file->destination), path))
    {
        return NULL;
    }
    char *temporary = file->temporary;
    size_t length = strlen(file->destination);
    memcpy(temporary, file->destination, length);
    memcpy(temporary + length, ".XXXXXX", sizeof(".XXXXXX"));

    /* Attempt creation directly. Existing XDG directories keep their modes.
     * A non-directory component will fail the next mkdir or mkstemp. */
    for (char *p = temporary; *p; ++p)
    {
        if (*p != '/' || p == temporary || p[-1] == '/')
        {
            continue;
        }
        *p = '\0';
        int result = mkdir(temporary, 0700);
        *p = '/';
        if (result != 0 && errno != EEXIST)
        {
            return NULL;
        }
    }

    int fd = mkstemp(temporary);
    if (fd < 0)
    {
        return NULL;
    }
    FILE *fp = fdopen(fd, "w");
    if (!fp)
    {
        close(fd);
        unlink(temporary);
    }
    return fp;
}

private_result_t private_file_finish(const private_file_t *file, FILE *fp, int write_result)
{
    private_result_t result = PRIVATE_WRITE_ERROR;
    if (fclose(fp) == 0 && write_result >= 0)
    {
        if (rename(file->temporary, file->destination) == 0)
            return PRIVATE_OK;
        result = PRIVATE_RENAME_ERROR;
    }
    (void)unlink(file->temporary);
    return result;
}

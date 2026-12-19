/* Create private files next to their destinations so rename stays atomic. */
#include "private_file.h"

#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

FILE *private_file_open(const char *path, char *temporary, size_t size)
{
    int n = snprintf(temporary, size, "%s.XXXXXX", path);
    if (n < 0 || (size_t)n >= size)
    {
        return NULL;
    }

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

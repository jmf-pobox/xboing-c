/* Create and publish each private file in the same pinned directory. */
#include "private_file.h"
#include "checked_fs.h"

#include <errno.h>
#include <fcntl.h>
#include <inttypes.h>
#include <sys/random.h>
#include <unistd.h>

static int create_temporary(private_file_t *file)
{
    for (int i = 0; i < 16; ++i)
    {
        uint64_t nonce;
        if (getentropy(&nonce, sizeof(nonce)) != 0)
            return -1;
        snprintf(file->temporary, sizeof(file->temporary), ".xboing-%016" PRIx64, nonce);
        int fd = openat(file->parent, file->temporary,
                        O_CREAT | O_EXCL | O_WRONLY | O_CLOEXEC | O_NOFOLLOW, 0600);
        if (fd >= 0 || errno != EEXIST)
            return fd;
    }
    return -1;
}

FILE *private_file_open(private_file_t *file, const char *path)
{
    file->parent = checked_parent(path, file->destination, sizeof(file->destination), true);
    if (file->parent < 0)
        return NULL;
    int fd = create_temporary(file);
    if (fd >= 0)
    {
        FILE *fp = fdopen(fd, "w");
        if (fp)
            return fp;
        close(fd);
        unlinkat(file->parent, file->temporary, 0);
    }
    close(file->parent);
    return NULL;
}

private_result_t private_file_finish(const private_file_t *file, FILE *fp, int write_result)
{
    private_result_t result = PRIVATE_WRITE_ERROR;
    if (fclose(fp) == 0 && write_result >= 0)
    {
        result = renameat(file->parent, file->temporary, file->parent, file->destination) == 0
                     ? PRIVATE_OK
                     : PRIVATE_RENAME_ERROR;
    }
    if (result != PRIVATE_OK)
        unlinkat(file->parent, file->temporary, 0);
    close(file->parent);
    return result;
}

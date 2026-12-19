/* A successful run must feed each complete input to the parser. */
#ifndef XBOING_FUZZ_INPUT_H
#define XBOING_FUZZ_INPUT_H

#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

/* Separate the write loop so tests can reproduce interrupted and short writes. */
typedef ssize_t (*fuzz_write_fn)(int, const void *, size_t);

static int prepare_fuzz_input(char *path, const uint8_t *data, size_t size, fuzz_write_fn writer)
{
    int fd = mkstemp(path);
    if (fd < 0)
    {
        int saved_errno = errno;
        perror("Cannot create fuzz input; run from a writable directory");
        errno = saved_errno;
        return -1;
    }
    while (size > 0)
    {
        ssize_t n = writer(fd, data, size);
        if (n < 0 && errno == EINTR)
            continue;
        if (n <= 0)
        {
            fputs("Cannot write fuzz input\n", stderr);
            close(fd);
            unlink(path);
            return -1;
        }
        size -= (size_t)n;
        data += n;
    }
    if (close(fd) != 0)
    {
        perror("Cannot close fuzz input");
        unlink(path);
        return -1;
    }
    return 0;
}

static inline void write_fuzz_input(char *path, const uint8_t *data, size_t size)
{
    if (prepare_fuzz_input(path, data, size, write) != 0)
        exit(EXIT_FAILURE);
}

#endif

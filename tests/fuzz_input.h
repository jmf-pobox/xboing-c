/* A successful run must feed each complete input to the parser. */
#ifndef XBOING_FUZZ_INPUT_H
#define XBOING_FUZZ_INPUT_H

#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

static void write_fuzz_input(char *path, const uint8_t *data, size_t size)
{
    int fd = mkstemp(path);
    if (fd < 0)
    {
        perror("Cannot create fuzz input; run from a writable directory");
        exit(EXIT_FAILURE);
    }
    while (size > 0)
    {
        ssize_t n = write(fd, data, size);
        if (n < 0 && errno == EINTR)
            continue;
        if (n <= 0)
        {
            fputs("Cannot write fuzz input\n", stderr);
            close(fd);
            unlink(path);
            exit(EXIT_FAILURE);
        }
        size -= (size_t)n;
        data += n;
    }
    if (close(fd) != 0)
    {
        perror("Cannot close fuzz input");
        unlink(path);
        exit(EXIT_FAILURE);
    }
}

#endif

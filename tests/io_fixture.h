/* CMocka setup for the three file writers. Each test owns one unique path. */
#ifndef XBOING_IO_FIXTURE_H
#define XBOING_IO_FIXTURE_H

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static char tmp_path[sizeof("xboing_io_XXXXXX")];

static int setup_tmpfile(void **state)
{
    (void)state;
    memcpy(tmp_path, "xboing_io_XXXXXX", sizeof(tmp_path));
    int fd = mkstemp(tmp_path);
    if (fd < 0)
    {
        return -1;
    }
    return close(fd);
}

static int teardown_tmpfile(void **state)
{
    (void)state;
    (void)remove(tmp_path);
    return 0;
}

#endif

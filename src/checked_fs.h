/* Directory-relative file access. The caller owns each returned descriptor or stream. */
#ifndef XBOING_CHECKED_FS_H
#define XBOING_CHECKED_FS_H

#include <dirent.h>
#include <stdbool.h>
#include <stdio.h>

int checked_parent(const char *path, char *leaf, size_t size, bool create);
DIR *checked_directory(const char *path);
FILE *checked_regular_read(const char *path);

#endif

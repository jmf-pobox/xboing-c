/* Directory-relative file access. The caller owns each returned descriptor or stream. */
#ifndef XBOING_CHECKED_FS_H
#define XBOING_CHECKED_FS_H

#include <dirent.h>
#include <stdbool.h>
#include <stdio.h>

int checked_parent(const char *path, char *leaf, size_t size, bool create);
DIR *checked_directory(const char *path);
/* Update mode is only for the locked global leaderboard. */
FILE *checked_regular_at(int parent, const char *leaf, bool update);
FILE *checked_regular_read(const char *path);

#endif

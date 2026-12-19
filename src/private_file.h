/* Temporary files for atomic replacement of a player's personal data. */
#ifndef PRIVATE_FILE_H
#define PRIVATE_FILE_H

#include <stdio.h>

/* The caller owns the stream and must rename or remove the returned path. */
FILE *private_file_open(const char *path, char *temporary, size_t size);

#endif

/* Temporary files for atomic replacement of a player's personal data. */
#ifndef PRIVATE_FILE_H
#define PRIVATE_FILE_H

#include <stdio.h>

typedef struct
{
    int parent;
    char destination[1024];
    char temporary[sizeof(".xboing-0000000000000000")];
} private_file_t;

typedef enum
{
    PRIVATE_OK,
    PRIVATE_WRITE_ERROR,
    PRIVATE_RENAME_ERROR
} private_result_t;

/* Finish every successful open, including when the serializer failed. */
FILE *private_file_open(private_file_t *file, const char *path);
/* Preserve permissions and ownership of existing shared editor levels. */
FILE *shared_level_open(private_file_t *file, const char *path);
private_result_t private_file_finish(const private_file_t *file, FILE *fp, int write_result);

#endif

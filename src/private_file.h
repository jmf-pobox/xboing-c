/* Temporary files for atomic replacement of a player's personal data. */
#ifndef PRIVATE_FILE_H
#define PRIVATE_FILE_H

#include <stdio.h>

typedef struct
{
    char destination[1024];
    char temporary[1024 + sizeof(".XXXXXX")];
} private_file_t;

typedef enum
{
    PRIVATE_OK,
    PRIVATE_WRITE_ERROR,
    PRIVATE_RENAME_ERROR
} private_result_t;

/* Read regular files only. Refuse symlinks at the final component. */
FILE *private_file_read(const char *path);
/* Finish every successful open, including when the serializer failed. */
FILE *private_file_open(private_file_t *file, const char *path);
private_result_t private_file_finish(const private_file_t *file, FILE *fp, int write_result);

#endif

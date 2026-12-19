/*
 * fuzz_highscore_io.c — libFuzzer harness for highscore_io_read().
 *
 * Feeds arbitrary byte sequences to the JSON highscore parser to catch
 * crashes, buffer overflows, and undefined behavior.
 *
 * Build: clang only (requires -fsanitize=fuzzer).
 * Run:   ./build/tests/fuzz_highscore_io -max_total_time=30
 */

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "fuzz_input.h"
#include "highscore_io.h"

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
    char path[] = "fuzz_highscore_XXXXXX";
    write_fuzz_input(path, data, size);

    highscore_table_t table;
    highscore_io_init_table(&table);
    highscore_io_read(path, &table);

    unlink(path);
    return 0;
}

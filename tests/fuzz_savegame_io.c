/*
 * fuzz_savegame_io.c — libFuzzer harness for savegame_io_read().
 *
 * Feeds arbitrary byte sequences to the JSON savegame parser to catch
 * crashes, buffer overflows, and undefined behavior.
 *
 * Build: clang only (requires -fsanitize=fuzzer).
 * Run:   ./build/tests/fuzz_savegame_io -max_total_time=30
 */

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "fuzz_input.h"
#include "savegame_io.h"

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
    char path[] = "fuzz_savegame_XXXXXX";
    write_fuzz_input(path, data, size);

    savegame_data_t data_out;
    savegame_io_init(&data_out);
    savegame_io_read(path, &data_out);

    unlink(path);
    return 0;
}

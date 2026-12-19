/* Verify the exact bytes a parser receives and cleanup on I/O errors. */
#include <setjmp.h>
#include <stdarg.h>
#include <stddef.h>

#include <cmocka.h>

#include "fuzz_input.h"

static const uint8_t bytes[] = {1, 0, 255, 42};

static ssize_t interrupted_then_short(int fd, const void *data, size_t size)
{
    static int interrupted = 0;
    if (!interrupted)
    {
        interrupted = 1;
        errno = EINTR;
        return -1;
    }
    return write(fd, data, size / 2 + 1);
}

static ssize_t fail_write(int fd, const void *data, size_t size)
{
    (void)fd;
    (void)data;
    (void)size;
    errno = ENOSPC;
    return -1;
}

static void test_exact_input(void **state)
{
    (void)state;
    char path[] = "short-write-XXXXXX";
    assert_int_equal(prepare_fuzz_input(path, bytes, sizeof(bytes), interrupted_then_short), 0);
    FILE *fp = fopen(path, "rb");
    assert_non_null(fp);
    uint8_t actual[sizeof(bytes)];
    assert_int_equal(fread(actual, 1, sizeof(actual), fp), sizeof(actual));
    assert_memory_equal(actual, bytes, sizeof(bytes));
    assert_int_equal(fgetc(fp), EOF);
    int close_status = fclose(fp);
    assert_int_equal(close_status, 0);
    assert_int_equal(unlink(path), 0);
}

static void test_failed_input(void **state)
{
    (void)state;
    /* macOS accepts a template without trailing Xs. A regular file cannot
     * be used as a parent directory on either supported platform. */
    char parent[] = "parent-XXXXXX";
    int fd = mkstemp(parent);
    assert_true(fd >= 0);
    int close_status = close(fd);
    char invalid[sizeof(parent) + sizeof("/child-XXXXXX")];
    snprintf(invalid, sizeof(invalid), "%s/child-XXXXXX", parent);
    int result = prepare_fuzz_input(invalid, bytes, sizeof(bytes), write);
    int failure = errno;
    int cleanup = unlink(parent);
    assert_int_equal(close_status, 0);
    assert_int_equal(cleanup, 0);
    assert_int_equal(result, -1);
    assert_int_equal(failure, ENOTDIR);
    char path[] = "failed-write-XXXXXX";
    assert_int_equal(prepare_fuzz_input(path, bytes, sizeof(bytes), fail_write), -1);
    assert_int_equal(access(path, F_OK), -1);
    assert_int_equal(errno, ENOENT);
}

int main(void)
{
    const struct CMUnitTest tests[] = {cmocka_unit_test(test_exact_input),
                                       cmocka_unit_test(test_failed_input)};
    return cmocka_run_group_tests(tests, NULL, NULL);
}

/* Exercise the public writers with a permissive umask and a stale temporary symlink. */
#include <setjmp.h>
#include <stdarg.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <unistd.h>

#include <cmocka.h>

#include "../src/private_file.h"
#include "config_io.h"
#include "highscore_io.h"
#include "savegame_io.h"

static void check_mode(const char *path, unsigned int expected)
{
    struct stat st;
    assert_int_equal(stat(path, &st), 0);
    assert_int_equal(st.st_mode & 0777, expected);
}

static void test_private_writes(void **state)
{
    (void)state;
    char root[] = "private-writes-XXXXXX";
    assert_non_null(mkdtemp(root));
    assert_int_equal(chdir(root), 0);
    mode_t mask = umask(0);
    config_data_t config;
    savegame_data_t save;
    highscore_table_t scores;
    config_io_init(&config);
    savegame_io_init(&save);
    highscore_io_init_table(&scores);
    assert_int_equal(config_io_write("data/config/file", &config), CONFIG_IO_OK);
    assert_int_equal(savegame_io_write("data/save/file", &save), SAVEGAME_IO_OK);
    assert_int_equal(highscore_io_write("data/score/file", &scores), HIGHSCORE_IO_OK);
    check_mode("data", 0700);
    check_mode("data/config", 0700);
    check_mode("data/save", 0700);
    check_mode("data/score", 0700);
    check_mode("data/config/file", 0600);
    check_mode("data/save/file", 0600);
    check_mode("data/score/file", 0600);
    assert_int_equal(symlink("victim", "file.tmp"), 0);
    assert_int_equal(config_io_write("file", &config), CONFIG_IO_OK);
    assert_int_equal(savegame_io_write("file", &save), SAVEGAME_IO_OK);
    assert_int_equal(highscore_io_write("file", &scores), HIGHSCORE_IO_OK);
    assert_int_equal(access("victim", F_OK), -1);
    assert_int_equal(config_io_write("file/child", &config), CONFIG_IO_ERR_OPEN);
    assert_int_equal(savegame_io_write("file/child", &save), SAVEGAME_IO_ERR_OPEN);
    assert_int_equal(highscore_io_write("file/child", &scores), HIGHSCORE_IO_ERR_OPEN);
    /* The installer provisions the score file before the first game. */
    assert_int_equal(highscore_io_write("global", &scores), HIGHSCORE_IO_OK);
    assert_int_equal(highscore_io_insert_global_atomic("global", 100, 1, 1, 1, 1, "A", NULL),
                     HIGHSCORE_IO_OK);
    check_mode("global.lock", 0660);
    struct stat before, after;
    assert_int_equal(chmod("global.lock", 0600), 0);
    assert_int_equal(stat("global.lock", &before), 0);
    assert_int_equal(highscore_io_insert_global_atomic("global", 200, 2, 2, 2, 2, "B", NULL),
                     HIGHSCORE_IO_OK);
    assert_int_equal(stat("global.lock", &after), 0);
    assert_int_equal(before.st_ino, after.st_ino);
    check_mode("global.lock", 0600);
    assert_int_equal(unlink("global.lock"), 0);
    assert_int_equal(symlink("file", "global.lock"), 0);
    assert_int_equal(highscore_io_insert_global_atomic("global", 300, 2, 2, 2, 2, "B", NULL),
                     HIGHSCORE_IO_ERR_OPEN);
    assert_int_equal(unlink("global.lock"), 0);
    assert_int_equal(symlink("global", "linked"), 0);
    assert_int_equal(highscore_io_insert_global_atomic("linked", 300, 2, 2, 2, 2, "B", NULL),
                     HIGHSCORE_IO_ERR_OPEN);
    assert_int_equal(unlink("linked.lock"), 0);
    assert_int_equal(unlink("linked"), 0);
    assert_int_equal(link("global", "alias"), 0);
    highscore_io_result_t linked =
        highscore_io_insert_global_atomic("global", 300, 2, 2, 2, 2, "B", NULL);
    assert_int_equal(unlink("alias"), 0);
    assert_int_equal(unlink("global.lock"), 0);
    assert_int_equal(linked, HIGHSCORE_IO_ERR_OPEN);
    assert_int_equal(highscore_io_read("global", &scores), HIGHSCORE_IO_OK);
    assert_int_equal(scores.entries[0].score, 200);
    assert_int_equal(unlink("global"), 0);
    umask(mask);
    assert_int_equal(unlink("file.tmp"), 0);
    assert_int_equal(unlink("file"), 0);
    assert_int_equal(unlink("data/config/file"), 0);
    assert_int_equal(unlink("data/save/file"), 0);
    assert_int_equal(unlink("data/score/file"), 0);
    assert_int_equal(rmdir("data/config"), 0);
    assert_int_equal(rmdir("data/save"), 0);
    assert_int_equal(rmdir("data/score"), 0);
    assert_int_equal(rmdir("data"), 0);
    assert_int_equal(chdir(".."), 0);
    assert_int_equal(rmdir(root), 0);
}

static void test_searchable_directory(void **state)
{
    (void)state;
    char root[] = "search-only-XXXXXX";
    assert_non_null(mkdtemp(root));
    assert_int_equal(chdir(root), 0);
    config_data_t config;
    config_io_init(&config);
    config.speed = 7;
    assert_int_equal(config_io_write("profile/config.toml", &config), CONFIG_IO_OK);
    assert_int_equal(config_io_write("profile/unlisted", &config), CONFIG_IO_OK);
    assert_int_equal(chmod("profile", 0100), 0);
    bool can_list = access("profile", R_OK) == 0;
    config_io_result_t unknown = config_io_read("profile/unlisted", &config);
    config_io_result_t result = config_io_read("profile/config.toml", &config);
    assert_int_equal(chmod("profile", 0700), 0);
    assert_int_equal(unlink("profile/unlisted"), 0);
    assert_int_equal(unlink("profile/config.toml"), 0);
    assert_int_equal(rmdir("profile"), 0);
    assert_int_equal(chdir(".."), 0);
    assert_int_equal(rmdir(root), 0);
    assert_int_equal(result, CONFIG_IO_OK);
    assert_int_equal(config.speed, 7);
    if (!can_list)
        assert_int_equal(unknown, CONFIG_IO_ERR_OPEN);
}

static void test_rename_during_write(void **state)
{
    (void)state;
    char root[] = "private-rename-XXXXXX";
    assert_non_null(mkdtemp(root));
    assert_int_equal(chdir(root), 0);
    private_file_t file;
    FILE *fp = private_file_open(&file, "parent/save");
    assert_non_null(fp);
    assert_int_equal(rename("parent", "moved"), 0);
    assert_int_equal(mkdir("parent", 0700), 0);
    private_result_t result = private_file_finish(&file, fp, fputs("saved", fp));
    assert_int_equal(result, PRIVATE_OK);
    assert_int_equal(access("parent/save", F_OK), -1);
    check_mode("moved/save", 0600);
    assert_int_equal(unlink("moved/save"), 0);
    fp = private_file_open(&file, "moved/abort");
    assert_non_null(fp);
    result = private_file_finish(&file, fp, -1);
    assert_int_equal(result, PRIVATE_WRITE_ERROR);
    assert_int_equal(access("moved/abort", F_OK), -1);
    assert_null(private_file_open(&file, "moved/../escape"));
    assert_null(private_file_open(&file, "moved/"));
    assert_int_equal(rmdir("moved"), 0);
    assert_int_equal(rmdir("parent"), 0);
    assert_int_equal(chdir(".."), 0);
    assert_int_equal(rmdir(root), 0);
}

int main(void)
{
    const struct CMUnitTest tests[] = {cmocka_unit_test(test_private_writes),
                                       cmocka_unit_test(test_searchable_directory),
                                       cmocka_unit_test(test_rename_during_write)};
    return cmocka_run_group_tests(tests, NULL, NULL);
}

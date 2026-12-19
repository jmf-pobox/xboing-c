/* Smoke-test file-backed fuzz harnesses without requiring libFuzzer. */
#include <stdint.h>
#include <stdlib.h>
#include <sys/resource.h>
#include <sys/wait.h>
#include <unistd.h>

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size);

int main(void)
{
    static const uint8_t bytes[] = {'{', '}', '\n', 0, 255};
    for (size_t length = 0; length <= sizeof(bytes); ++length)
    {
        if (LLVMFuzzerTestOneInput(bytes, length) != 0)
            return EXIT_FAILURE;
    }

    /* A parser cannot run if the fixture cannot be created. Exhaust file
     * descriptors in a child so this check works even when run as root. */
    pid_t pid = fork();
    if (pid < 0)
        return EXIT_FAILURE;
    if (pid == 0)
    {
        struct rlimit limit = {0, 0};
        if (setrlimit(RLIMIT_NOFILE, &limit) != 0)
            _exit(2);
        LLVMFuzzerTestOneInput(bytes, sizeof(bytes));
        _exit(0);
    }
    int status = 0;
    if (waitpid(pid, &status, 0) != pid || !WIFEXITED(status) || WEXITSTATUS(status) != EXIT_FAILURE)
        return EXIT_FAILURE;
    return EXIT_SUCCESS;
}

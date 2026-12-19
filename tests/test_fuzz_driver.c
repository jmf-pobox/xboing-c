/* Smoke-test file-backed fuzz harnesses without requiring libFuzzer. */
#include <stdint.h>
#include <stdlib.h>

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size);

int main(void)
{
    static const uint8_t bytes[] = {'{', '}', '\n', 0, 255};
    for (size_t length = 0; length <= sizeof(bytes); ++length)
    {
        if (LLVMFuzzerTestOneInput(bytes, length) != 0)
            return EXIT_FAILURE;
    }

    return EXIT_SUCCESS;
}

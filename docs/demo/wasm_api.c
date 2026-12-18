#include <stddef.h>
#include <stdint.h>
#include "mutavex.h"

__attribute__((visibility("default")))
int mutavex_demo_derive(const uint8_t *key, size_t key_len,
                        const uint8_t *context, size_t context_len,
                        uint8_t *output, size_t output_len)
{
    return mutavex_derive(key, key_len, context, context_len,
                          output, output_len) ? 1 : 0;
}

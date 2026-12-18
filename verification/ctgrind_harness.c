#include "mutavex.h"
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <valgrind/memcheck.h>

int main(int argc, char **argv)
{
    static const size_t key_lengths[] = {16u, 32u, 64u, 128u, 256u};
    static const size_t context_lengths[] = {0u, 32u, 64u};
    static const size_t output_lengths[] = {1u, 32u, 136u};
    uint8_t key[256], context[64], output[136];
    volatile uint32_t sink = 0u;
    for (size_t i = 0u; i < sizeof key; ++i) key[i] = (uint8_t)(i * 37u + 11u);
    for (size_t i = 0u; i < sizeof context; ++i) context[i] = (uint8_t)(i * 19u + 7u);
    if (argc == 2 && strcmp(argv[1], "positive-control") == 0) {
        VALGRIND_MAKE_MEM_UNDEFINED(key, 1u);
        if ((key[0] & 1u) != 0u) sink = 1u;
        VALGRIND_MAKE_MEM_DEFINED(key, 1u);
        printf("positive-control=%u\n", sink);
        return 0;
    }
    for (size_t ki = 0u; ki < sizeof key_lengths / sizeof key_lengths[0]; ++ki)
        for (size_t ci = 0u; ci < sizeof context_lengths / sizeof context_lengths[0]; ++ci)
            for (size_t oi = 0u; oi < sizeof output_lengths / sizeof output_lengths[0]; ++oi) {
                const size_t kn = key_lengths[ki], cn = context_lengths[ci], on = output_lengths[oi];
                VALGRIND_MAKE_MEM_UNDEFINED(key, kn);
                if (cn != 0u) VALGRIND_MAKE_MEM_UNDEFINED(context, cn);
                if (!mutavex_derive(key, kn, context, cn, output, on)) return 2;
                VALGRIND_MAKE_MEM_DEFINED(key, kn);
                if (cn != 0u) VALGRIND_MAKE_MEM_DEFINED(context, cn);
                VALGRIND_MAKE_MEM_DEFINED(output, on);
                sink ^= output[on - 1u];
            }
    printf("tainted-derivations=45 sink=%u\n", sink);
    return 0;
}

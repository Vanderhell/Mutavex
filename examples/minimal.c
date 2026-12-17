#include "mutavex.h"

#include <stdint.h>
#include <stdio.h>

int main(void)
{
    uint8_t key[32] = {0};
    const uint8_t context[] = {UINT8_C(0), UINT8_C(0x7f), UINT8_C(0xff)};
    uint8_t output[64];

    if (!mutavex_derive(key, sizeof key, context, sizeof context,
                        output, sizeof output)) {
        return 1;
    }
    (void)printf("derived %zu bytes\n", sizeof output);
    return 0;
}

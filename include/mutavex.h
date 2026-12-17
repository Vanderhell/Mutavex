#ifndef MUTAVEX_H
#define MUTAVEX_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/*
 * Derive output_len bytes from a supported binary key and binary context.
 * key must point to key_len readable bytes. context may be NULL only when
 * context_len is zero; output may be NULL only when output_len is zero.
 * output must not overlap key or context. Invalid arguments return false
 * without modifying output.
 */
bool mutavex_derive(const uint8_t *key, size_t key_len,
                    const uint8_t *context, size_t context_len,
                    uint8_t *output, size_t output_len);

#ifdef __cplusplus
}
#endif

#endif

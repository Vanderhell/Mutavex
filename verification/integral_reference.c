#ifdef MUTAVEX_DIRECT_PAIR_TRAVERSAL
#undef MUTAVEX_DIRECT_PAIR_TRAVERSAL
#endif
#define MUTAVEX_DIRECT_PAIR_TRAVERSAL 0
#ifdef MUTAVEX_OUTPUT_PRECOMPUTATION
#undef MUTAVEX_OUTPUT_PRECOMPUTATION
#endif
#define MUTAVEX_OUTPUT_PRECOMPUTATION 0
#define mutavex_derive integral_reference_reference_derive
#include "../src/mutavex.c"
#undef mutavex_derive

void integral_reference_bind(const uint8_t key[16], const uint8_t context[32],
                           uint32_t state[16])
{
    for (size_t i = 0u; i < 16u; ++i) state[i] = GAMMA * (uint32_t)(i + 1u);
    for (size_t i = 0u; i < 4u; ++i) state[i] ^= load_le32(key + 4u * i);
    state[15] ^= UINT32_C(16);
    state[14] ^= UINT32_C(32);
    permute(state, 16u, UINT32_C(0x494E4954));
    for (size_t i = 0u; i < 8u; ++i) state[i] ^= load_le32(context + 4u * i);
    permute(state, 16u, UINT32_C(0x44415441));
    {
        uint8_t final_block[32] = {UINT8_C(0x80)};
        for (size_t i = 0u; i < 8u; ++i) state[i] ^= load_le32(final_block + 4u * i);
    }
    permute(state, 16u, UINT32_C(0x46494E4C));
}

void integral_reference_output_block(const uint32_t state[16], uint64_t index,
                                   uint8_t output[32])
{
    uint32_t scratch[16];
    output_block(state, scratch, 16u, index, output, 32u);
    secure_zero_words32(scratch, 16u);
}

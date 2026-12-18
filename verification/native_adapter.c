#include "../src/mutavex.c"
#if defined(_WIN32)
#define VERIFY_EXPORT __declspec(dllexport)
#else
#define VERIFY_EXPORT __attribute__((visibility("default")))
#endif
static uint32_t inverse_cell(uint32_t y,uint32_t b,uint32_t c){const uint32_t u=(uint32_t)((uint64_t)(b^c)*(uint64_t)MUL),v=u^(u>>16),r=v&31u,q=(v>>6)&31u,m=0u-((v>>5)&1u),d=rol32((uint32_t)(v+c),q)^b,z=rol32(y,0u-r)^(d&m);return z-(d&~m);}
VERIFY_EXPORT uint32_t mutavex_test_cell(uint32_t a,uint32_t b,uint32_t c){return cell(a,b,c);}
VERIFY_EXPORT uint32_t mutavex_test_derive_inverse(uint32_t y,uint32_t b,uint32_t c){return inverse_cell(y,b,c);}
VERIFY_EXPORT bool mutavex_test_derive(const uint8_t*k,size_t kl,const uint8_t*c,size_t cl,uint8_t*o,size_t ol){return mutavex_derive(k,kl,c,cl,o,ol);}
VERIFY_EXPORT void mutavex_test_output_block(const uint32_t*s,size_t n,uint64_t i,uint8_t o[32]){uint32_t z[MAX_WORDS];memcpy(z,s,n*sizeof(uint32_t));output_block_prefix(z,n,i,o,32u,0);}

VERIFY_EXPORT int mutavex_test_permute_prefix(uint32_t *s,size_t n,
                                               uint32_t domain,
                                               unsigned stage_count)
{
    if (s == NULL || !(n == 16u || n == 32u || n == 64u || n == 128u)) return 0;
    const unsigned depth = log2_words(n);
    if (stage_count > 2u * depth) return 0;
    for (unsigned stage = 0u; stage < stage_count; ++stage) {
        const unsigned dimension = permutation_dimension(stage, depth, domain);
        permute_stage_scalar(s, n, domain, stage, dimension);
    }
    return 1;
}

VERIFY_EXPORT int mutavex_test_permute_window(uint32_t *s,size_t n,
                                               uint32_t domain,
                                               unsigned first_stage,
                                               unsigned stage_count)
{
    if (s == NULL || !(n == 16u || n == 32u || n == 64u || n == 128u)) return 0;
    const unsigned depth = log2_words(n);
    if (first_stage > 2u * depth || stage_count > 2u * depth - first_stage) return 0;
    for (unsigned stage = first_stage; stage < first_stage + stage_count; ++stage) {
        const unsigned dimension = permutation_dimension(stage, depth, domain);
        permute_stage_scalar(s, n, domain, stage, dimension);
    }
    return 1;
}

VERIFY_EXPORT int mutavex_test_reduced_derive(const uint8_t *key,size_t key_len,
                                               const uint8_t *context,size_t context_len,
                                               unsigned output_stage_count,
                                               uint8_t output[32])
{
    if (key == NULL || output == NULL || (context == NULL && context_len != 0u) ||
        context_len > UINT32_MAX ||
        !(key_len == 16u || key_len == 32u || key_len == 64u ||
          key_len == 128u || key_len == 256u)) return 0;
    const size_t key_words = key_len / 4u;
    const size_t n = key_words < 8u ? 16u : 2u * key_words;
    const unsigned depth = log2_words(n);
    if (output_stage_count > 2u * depth) return 0;

    uint32_t state[MAX_WORDS];
    for (size_t i = 0u; i < n; ++i) state[i] = GAMMA * (uint32_t)(i + 1u);
    for (size_t i = 0u; i < key_words; ++i) state[i] ^= load_le32(key + 4u * i);
    state[n - 1u] ^= (uint32_t)key_len;
    state[n - 2u] ^= (uint32_t)context_len;
    permute(state, n, UINT32_C(0x494E4954));

    size_t offset = 0u;
    while (context_len - offset >= 32u) {
        for (size_t i = 0u; i < 8u; ++i)
            state[i] ^= load_le32(context + offset + 4u * i);
        permute(state, n, UINT32_C(0x44415441));
        offset += 32u;
    }
    uint8_t final_block[32] = {0};
    const size_t remaining = context_len - offset;
    if (remaining != 0u) memcpy(final_block, context + offset, remaining);
    final_block[remaining] = UINT8_C(0x80);
    for (size_t i = 0u; i < 8u; ++i)
        state[i] ^= load_le32(final_block + 4u * i);
    permute(state, n, UINT32_C(0x46494E4C));

    state[n - 2u] ^= 0u;
    state[n - 1u] ^= 0u;
    for (unsigned stage = 0u; stage < output_stage_count; ++stage) {
        const unsigned dimension = permutation_dimension(stage, depth,
                                                          UINT32_C(0x4F555450));
        permute_stage_scalar(state, n, UINT32_C(0x4F555450), stage, dimension);
    }
    for (size_t i = 0u; i < 8u; ++i) store_le32(output + 4u * i, state[i]);
    return 1;
}

VERIFY_EXPORT int mutavex_test_context_state(const uint8_t *key,size_t key_len,
                                              const uint8_t *context,size_t context_len,
                                              uint32_t *output,size_t output_capacity,
                                              size_t *word_count)
{
    if (key == NULL || output == NULL || word_count == NULL ||
        (context == NULL && context_len != 0u) || context_len > UINT32_MAX ||
        !(key_len == 16u || key_len == 32u || key_len == 64u ||
          key_len == 128u || key_len == 256u)) return 0;
    const size_t key_words = key_len / 4u;
    const size_t n = key_words < 8u ? 16u : 2u * key_words;
    if (output_capacity < n) return 0;
    uint32_t state[MAX_WORDS];
    for (size_t i = 0u; i < n; ++i) state[i] = GAMMA * (uint32_t)(i + 1u);
    for (size_t i = 0u; i < key_words; ++i) state[i] ^= load_le32(key + 4u * i);
    state[n - 1u] ^= (uint32_t)key_len;
    state[n - 2u] ^= (uint32_t)context_len;
    permute(state, n, UINT32_C(0x494E4954));
    size_t offset = 0u;
    while (context_len - offset >= 32u) {
        for (size_t i = 0u; i < 8u; ++i)
            state[i] ^= load_le32(context + offset + 4u * i);
        permute(state, n, UINT32_C(0x44415441));
        offset += 32u;
    }
    uint8_t final_block[32] = {0};
    const size_t remaining = context_len - offset;
    if (remaining != 0u) memcpy(final_block, context + offset, remaining);
    final_block[remaining] = UINT8_C(0x80);
    for (size_t i = 0u; i < 8u; ++i)
        state[i] ^= load_le32(final_block + 4u * i);
    permute(state, n, UINT32_C(0x46494E4C));
    memcpy(output, state, n * sizeof(uint32_t));
    *word_count = n;
    return 1;
}

#ifndef MUTAVEX_PARALLEL_BACKEND
#define MUTAVEX_PARALLEL_BACKEND 1
#endif
#ifndef MUTAVEX_PARALLEL_MIN_BATCH
#define MUTAVEX_PARALLEL_MIN_BATCH 3u
#endif

#if MUTAVEX_PARALLEL_BACKEND == 2
#define MUTAVEX_USE_AVX2 1
#define MUTAVEX_OUTPUT_PRECOMPUTATION 1
#define MUTAVEX_PACKED_SMALL_DIMENSIONS 1
#define MUTAVEX_DIRECT_SERIALIZATION 1
#endif
#if MUTAVEX_PARALLEL_BACKEND == 2
#define mutavex_derive parallel8_avx2_single_derive
#else
#define mutavex_derive parallel8_scalar_single_derive
#endif
#include "../src/mutavex.c"

#if defined(_WIN32)
#define MUTAVEX_PARALLEL_EXPORT __declspec(dllexport)
#else
#define MUTAVEX_PARALLEL_EXPORT __attribute__((visibility("default")))
#endif

static int parallel8_valid(const uint8_t *key, size_t key_len,
                        const uint8_t *const contexts[8], size_t context_len,
                        uint8_t *const outputs[8], size_t output_len)
{
    if (key == NULL || contexts == NULL || outputs == NULL ||
        (context_len != 0u && context_len > UINT32_MAX) ||
        !(key_len == 16u || key_len == 32u || key_len == 64u ||
          key_len == 128u || key_len == 256u) ||
        output_len == 0u || output_len > 32u) return 0;
    for (size_t lane = 0u; lane < 8u; ++lane) {
        if ((contexts[lane] == NULL && context_len != 0u) || outputs[lane] == NULL)
            return 0;
    }
    return 1;
}

static size_t parallel8_prepare(const uint8_t *key, size_t key_len,
                             size_t context_len, uint32_t state[MAX_WORDS])
{
    const size_t key_words = key_len / 4u;
    const size_t words = key_words < 8u ? 16u : 2u * key_words;
    for (size_t i = 0u; i < words; ++i)
        state[i] = GAMMA * (uint32_t)(i + 1u);
    for (size_t i = 0u; i < key_words; ++i)
        state[i] ^= load_le32(key + 4u * i);
    state[words - 1u] ^= (uint32_t)key_len;
    state[words - 2u] ^= (uint32_t)context_len;
    permute(state, words, UINT32_C(0x494E4954));
    return words;
}

static void parallel8_bind_scalar(uint32_t state[MAX_WORDS], size_t words,
                               const uint8_t *context, size_t context_len)
{
    size_t offset = 0u;
    while (context_len - offset >= 32u) {
        for (size_t i = 0u; i < 8u; ++i)
            state[i] ^= load_le32(context + offset + 4u * i);
        permute(state, words, UINT32_C(0x44415441));
        offset += 32u;
    }
    uint8_t final_block[32] = {0};
    const size_t remaining = context_len - offset;
    if (remaining != 0u) memcpy(final_block, context + offset, remaining);
    final_block[remaining] = UINT8_C(0x80);
    for (size_t i = 0u; i < 8u; ++i)
        state[i] ^= load_le32(final_block + 4u * i);
    permute(state, words, UINT32_C(0x46494E4C));
}

MUTAVEX_PARALLEL_EXPORT size_t parallel8_state_words(size_t key_len)
{
    return key_len < 32u ? 16u : key_len / 2u;
}

MUTAVEX_PARALLEL_EXPORT int parallel8_scalar_batch(const uint8_t *key, size_t key_len,
                                      const uint8_t *const contexts[8],
                                      size_t context_len,
                                      uint8_t *const outputs[8], size_t output_len)
{
    if (!parallel8_valid(key, key_len, contexts, context_len, outputs, output_len))
        return 0;
    uint32_t initialized[MAX_WORDS];
    const size_t words = parallel8_prepare(key, key_len, context_len, initialized);
    for (size_t lane = 0u; lane < 8u; ++lane) {
        uint32_t state[MAX_WORDS];
        memcpy(state, initialized, words * sizeof(uint32_t));
        parallel8_bind_scalar(state, words, contexts[lane], context_len);
        uint32_t work[MAX_WORDS];
        memcpy(work, state, words * sizeof(uint32_t));
        output_block_prefix(work, words, UINT64_C(0), outputs[lane], output_len, 0);
    }
    return 1;
}

#if MUTAVEX_PARALLEL_BACKEND == 2
static void parallel8_permute_soa(__m256i state[MAX_WORDS], size_t words,
                               uint32_t domain)
{
    const unsigned depth = log2_words(words);
    for (unsigned stage = 0u; stage < 2u * depth; ++stage) {
        const unsigned dimension = permutation_dimension(stage, depth, domain);
        const size_t mask = (size_t)1u << dimension;
        for (size_t i = 0u; i < words; ++i) {
            if ((i & mask) != 0u) continue;
            const size_t j = i | mask;
            const uint32_t c_word = domain + GAMMA *
                (uint32_t)(1u + words * stage + i);
            const uint32_t d_word = domain + GAMMA *
                (uint32_t)(1u + words * stage + j);
            const __m256i a = cell_vector(state[i], state[j],
                                           _mm256_set1_epi32((int)c_word));
            const __m256i b = cell_vector(state[j], a,
                                           _mm256_set1_epi32((int)d_word));
            state[i] = a;
            state[j] = b;
        }
    }
}

static uint32_t parallel8_context_word(const uint8_t *context, size_t offset,
                                    size_t remaining, size_t word)
{
    uint8_t bytes[4];
    for (size_t b = 0u; b < 4u; ++b) {
        const size_t position = 4u * word + b;
        bytes[b] = position < remaining ? context[offset + position] :
                   (position == remaining ? UINT8_C(0x80) : UINT8_C(0));
    }
    return load_le32(bytes);
}

static void parallel8_absorb_soa(__m256i state[MAX_WORDS], size_t words,
                              const uint8_t *const contexts[8], size_t context_len)
{
    size_t offset = 0u;
    while (context_len - offset >= 32u) {
        for (size_t word = 0u; word < 8u; ++word) {
            uint32_t lane_words[8];
            for (size_t lane = 0u; lane < 8u; ++lane)
                lane_words[lane] = load_le32(contexts[lane] + offset + 4u * word);
            state[word] = _mm256_xor_si256(state[word],
                _mm256_loadu_si256((const __m256i *)(const void *)lane_words));
        }
        parallel8_permute_soa(state, words, UINT32_C(0x44415441));
        offset += 32u;
    }
    const size_t remaining = context_len - offset;
    for (size_t word = 0u; word < 8u; ++word) {
        uint32_t lane_words[8];
        for (size_t lane = 0u; lane < 8u; ++lane)
            lane_words[lane] = parallel8_context_word(contexts[lane], offset,
                                                    remaining, word);
        state[word] = _mm256_xor_si256(state[word],
            _mm256_loadu_si256((const __m256i *)(const void *)lane_words));
    }
    parallel8_permute_soa(state, words, UINT32_C(0x46494E4C));
}

static void flexible_absorb_soa(__m256i state[MAX_WORDS], size_t words,
                              const uint8_t *const contexts[8], size_t context_len,
                              size_t active_lanes)
{
    size_t offset = 0u;
    while (context_len - offset >= 32u) {
        for (size_t word = 0u; word < 8u; ++word) {
            uint32_t lane_words[8] = {0u};
            for (size_t lane = 0u; lane < active_lanes; ++lane)
                lane_words[lane] = load_le32(contexts[lane] + offset + 4u * word);
            state[word] = _mm256_xor_si256(state[word],
                _mm256_loadu_si256((const __m256i *)(const void *)lane_words));
        }
        parallel8_permute_soa(state, words, UINT32_C(0x44415441));
        offset += 32u;
    }
    const size_t remaining = context_len - offset;
    for (size_t word = 0u; word < 8u; ++word) {
        uint32_t lane_words[8] = {0u};
        for (size_t lane = 0u; lane < active_lanes; ++lane)
            lane_words[lane] = parallel8_context_word(contexts[lane], offset,
                                                    remaining, word);
        state[word] = _mm256_xor_si256(state[word],
            _mm256_loadu_si256((const __m256i *)(const void *)lane_words));
    }
    parallel8_permute_soa(state, words, UINT32_C(0x46494E4C));
}

static void parallel8_output_second_soa(__m256i state[MAX_WORDS], size_t words,
                                     size_t required)
{
    const unsigned depth = log2_words(words);
    for (unsigned dimension = 0u; dimension < depth; ++dimension) {
        const unsigned stage = depth + dimension;
        const size_t m = (size_t)1u << dimension;
        const size_t limit = m < required ? m : required;
        const uint32_t stage_constant = UINT32_C(0x4F555450) + GAMMA *
            (uint32_t)(1u + words * stage);
        for (size_t base = 0u; base < words; base += 2u * m) {
            for (size_t offset = 0u; offset < limit; ++offset) {
                const size_t i = base + offset;
                const size_t j = i + m;
                const uint32_t c_word = stage_constant + GAMMA * (uint32_t)i;
                const __m256i a = cell_vector(state[i], state[j],
                    _mm256_set1_epi32((int)c_word));
                const __m256i old_b = state[j];
                state[i] = a;
                if (offset + m < required) {
                    state[j] = cell_vector(old_b, a,
                        _mm256_set1_epi32((int)(c_word + GAMMA * (uint32_t)m)));
                }
            }
        }
    }
}

static void parallel8_output_soa(__m256i state[MAX_WORDS], size_t words, size_t required)
{
    const unsigned depth = log2_words(words);
    for (unsigned stage = 0u; stage < depth; ++stage) {
        const size_t mask = (size_t)1u << stage;
        for (size_t i = 0u; i < words; ++i) {
            if ((i & mask) != 0u) continue;
            const size_t j = i | mask;
            const uint32_t c_word = UINT32_C(0x4F555450) + GAMMA *
                (uint32_t)(1u + words * stage + i);
            const uint32_t d_word = UINT32_C(0x4F555450) + GAMMA *
                (uint32_t)(1u + words * stage + j);
            const __m256i a = cell_vector(state[i], state[j],
                                           _mm256_set1_epi32((int)c_word));
            state[i] = a;
            state[j] = cell_vector(state[j], a,
                                   _mm256_set1_epi32((int)d_word));
        }
    }
    parallel8_output_second_soa(state, words, required);
}

static void flexible_precompute_soa(__m256i state[MAX_WORDS], size_t words)
{
    const unsigned depth = log2_words(words);
    for (unsigned dimension = 1u; dimension < depth; ++dimension) {
        const size_t m = (size_t)1u << dimension;
        const size_t begin = words - 2u * m;
        const size_t end = words - m;
        for (unsigned stage = 0u; stage < dimension; ++stage) {
            const size_t distance = (size_t)1u << stage;
            const uint32_t stage_constant = UINT32_C(0x4F555450) + GAMMA *
                (uint32_t)(1u + words * stage);
            for (size_t base = begin; base < end; base += 2u * distance) {
                for (size_t offset = 0u; offset < distance; ++offset) {
                    const size_t i = base + offset;
                    const size_t j = i + distance;
                    const uint32_t c_word = stage_constant + GAMMA * (uint32_t)i;
                    const uint32_t e_word = c_word + GAMMA * (uint32_t)distance;
                    const __m256i a = cell_vector(state[i], state[j],
                        _mm256_set1_epi32((int)c_word));
                    const __m256i b = cell_vector(state[j], a,
                        _mm256_set1_epi32((int)e_word));
                    state[i] = a;
                    state[j] = b;
                }
            }
        }
    }
}

static void flexible_first_dynamic_soa(__m256i state[MAX_WORDS], size_t words,
                                     __m256i counter_low, __m256i counter_high)
{
    const unsigned depth = log2_words(words);
    state[words - 2u] = _mm256_xor_si256(state[words - 2u], counter_low);
    state[words - 1u] = _mm256_xor_si256(state[words - 1u], counter_high);
    for (unsigned dimension = 0u; dimension < depth; ++dimension) {
        const size_t m = (size_t)1u << dimension;
        const size_t begin = words - 2u * m;
        const uint32_t stage_constant = UINT32_C(0x4F555450) + GAMMA *
            (uint32_t)(1u + words * dimension);
        for (size_t i = begin; i < begin + m; ++i) {
            const size_t j = i + m;
            const uint32_t c_word = stage_constant + GAMMA * (uint32_t)i;
            const uint32_t e_word = c_word + GAMMA * (uint32_t)m;
            const __m256i a = cell_vector(state[i], state[j],
                _mm256_set1_epi32((int)c_word));
            const __m256i b = cell_vector(state[j], a,
                _mm256_set1_epi32((int)e_word));
            state[i] = a;
            state[j] = b;
        }
    }
}

static void flexible_first_full_soa(__m256i state[MAX_WORDS], size_t words)
{
    const unsigned depth = log2_words(words);
    for (unsigned stage = 0u; stage < depth; ++stage) {
        const size_t mask = (size_t)1u << stage;
        const uint32_t stage_constant = UINT32_C(0x4F555450) + GAMMA *
            (uint32_t)(1u + words * stage);
        for (size_t i = 0u; i < words; ++i) {
            if ((i & mask) != 0u) continue;
            const size_t j = i | mask;
            const uint32_t c_word = stage_constant + GAMMA * (uint32_t)i;
            const uint32_t d_word = stage_constant + GAMMA * (uint32_t)j;
            const __m256i a = cell_vector(state[i], state[j],
                _mm256_set1_epi32((int)c_word));
            const __m256i b = cell_vector(state[j], a,
                _mm256_set1_epi32((int)d_word));
            state[i] = a;
            state[j] = b;
        }
    }
}

static int flexible_valid(const uint8_t *key, size_t key_len,
                        const uint8_t *const contexts[8], size_t context_len,
                        uint8_t *const outputs[8], const size_t output_lengths[8],
                        size_t active_lanes)
{
    if (key == NULL || contexts == NULL || outputs == NULL || output_lengths == NULL ||
        active_lanes == 0u || active_lanes > 8u || context_len > UINT32_MAX ||
        !(key_len == 16u || key_len == 32u || key_len == 64u ||
          key_len == 128u || key_len == 256u)) return 0;
    for (size_t lane = 0u; lane < active_lanes; ++lane) {
        if (output_lengths[lane] > 136u ||
            (contexts[lane] == NULL && context_len != 0u) ||
            (outputs[lane] == NULL && output_lengths[lane] != 0u)) return 0;
    }
    return 1;
}

MUTAVEX_PARALLEL_EXPORT int flexible_avx2_parallel(const uint8_t *key, size_t key_len,
                                       const uint8_t *const contexts[8],
                                       size_t context_len, uint8_t *const outputs[8],
                                       const size_t output_lengths[8], size_t active_lanes)
{
    if (!flexible_valid(key, key_len, contexts, context_len, outputs,
                      output_lengths, active_lanes)) return 0;
    size_t maximum_output = 0u;
    for (size_t lane = 0u; lane < active_lanes; ++lane)
        if (output_lengths[lane] > maximum_output) maximum_output = output_lengths[lane];
    if (maximum_output == 0u) return 1;

    uint32_t initialized[MAX_WORDS];
    const size_t words = parallel8_prepare(key, key_len, context_len, initialized);
    __m256i bound[MAX_WORDS];
    for (size_t word = 0u; word < words; ++word) {
        uint32_t lane_words[8];
        for (size_t lane = 0u; lane < 8u; ++lane)
            lane_words[lane] = lane < active_lanes ? initialized[word] :
                (UINT32_C(0xA5A50000) ^ (uint32_t)(word * 257u + lane));
        bound[word] = _mm256_loadu_si256((const __m256i *)(const void *)lane_words);
    }
    flexible_absorb_soa(bound, words, contexts, context_len, active_lanes);

    const size_t block_count = (maximum_output + 31u) >> 5;
    const int prepared = maximum_output >= 136u;
    __m256i prepared_state[MAX_WORDS];
    if (prepared) {
        memcpy(prepared_state, bound, words * sizeof(__m256i));
        flexible_precompute_soa(prepared_state, words);
    }
    for (size_t block = 0u; block < block_count; ++block) {
        size_t takes[8] = {0u};
        size_t maximum_take = 0u;
        uint32_t low[8] = {0u}, high[8] = {0u};
        for (size_t lane = 0u; lane < active_lanes; ++lane) {
            const size_t offset = block << 5;
            const size_t remaining = output_lengths[lane] > offset ?
                output_lengths[lane] - offset : 0u;
            takes[lane] = remaining < 32u ? remaining : 32u;
            if (takes[lane] > maximum_take) maximum_take = takes[lane];
            if (takes[lane] != 0u) low[lane] = (uint32_t)block;
        }
        if (maximum_take == 0u) continue;
        const size_t required = (maximum_take + 3u) >> 2;
        __m256i work[MAX_WORDS];
        memcpy(work, prepared ? prepared_state : bound, words * sizeof(__m256i));
        const __m256i counter_low = _mm256_loadu_si256((const __m256i *)(const void *)low);
        const __m256i counter_high = _mm256_loadu_si256((const __m256i *)(const void *)high);
        if (prepared) {
            flexible_first_dynamic_soa(work, words, counter_low, counter_high);
        } else {
            work[words - 2u] = _mm256_xor_si256(work[words - 2u], counter_low);
            work[words - 1u] = _mm256_xor_si256(work[words - 1u], counter_high);
            flexible_first_full_soa(work, words);
        }
        parallel8_output_second_soa(work, words, required);
        for (size_t word = 0u; word < required; ++word) {
            uint32_t lane_words[8];
            _mm256_storeu_si256((__m256i *)(void *)lane_words, work[word]);
            const size_t offset = block << 5;
            for (size_t lane = 0u; lane < active_lanes; ++lane) {
                if (takes[lane] == 0u) continue;
                const size_t word_offset = word << 2;
                if (word_offset >= takes[lane]) continue;
                const size_t count = takes[lane] - word_offset < 4u ?
                    takes[lane] - word_offset : 4u;
                uint8_t encoded[4];
                store_le32(encoded, lane_words[lane]);
                memcpy(outputs[lane] + offset + word_offset, encoded, count);
            }
        }
    }
    return 1;
}

MUTAVEX_PARALLEL_EXPORT int flexible_avx2_batch(const uint8_t *key, size_t key_len,
                                    const uint8_t *const contexts[8],
                                    size_t context_len, uint8_t *const outputs[8],
                                    const size_t output_lengths[8], size_t active_lanes)
{
    if (!flexible_valid(key, key_len, contexts, context_len, outputs,
                      output_lengths, active_lanes)) return 0;
    if (active_lanes < (size_t)MUTAVEX_PARALLEL_MIN_BATCH) {
        for (size_t lane = 0u; lane < active_lanes; ++lane) {
            if (!parallel8_avx2_single_derive(key, key_len, contexts[lane], context_len,
                                           outputs[lane], output_lengths[lane])) return 0;
        }
        return 1;
    }
    return flexible_avx2_parallel(key, key_len, contexts, context_len, outputs,
                                output_lengths, active_lanes);
}

MUTAVEX_PARALLEL_EXPORT int parallel8_avx2_batch(const uint8_t *key, size_t key_len,
                                    const uint8_t *const contexts[8],
                                    size_t context_len,
                                    uint8_t *const outputs[8], size_t output_len)
{
    if (!parallel8_valid(key, key_len, contexts, context_len, outputs, output_len))
        return 0;
    uint32_t initialized[MAX_WORDS];
    const size_t words = parallel8_prepare(key, key_len, context_len, initialized);
    __m256i state[MAX_WORDS];
    for (size_t word = 0u; word < words; ++word)
        state[word] = _mm256_set1_epi32((int)initialized[word]);
    parallel8_absorb_soa(state, words, contexts, context_len);
    parallel8_output_soa(state, words, (output_len + 3u) / 4u);
    for (size_t word = 0u; word < (output_len + 3u) / 4u; ++word) {
        uint32_t lane_words[8];
        _mm256_storeu_si256((__m256i *)(void *)lane_words, state[word]);
        for (size_t lane = 0u; lane < 8u; ++lane) {
            const size_t offset = 4u * word;
            const size_t count = output_len - offset < 4u ? output_len - offset : 4u;
            uint8_t encoded[4];
            store_le32(encoded, lane_words[lane]);
            memcpy(outputs[lane] + offset, encoded, count);
        }
    }
    return 1;
}
#endif

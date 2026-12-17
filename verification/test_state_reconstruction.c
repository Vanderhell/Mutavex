#include <inttypes.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define mutavex_derive state_derive
#include "../src/mutavex.c"
#undef mutavex_derive

#define state_SEED UINT64_C(0xE150C0DE20261215)
#define WIDTH_COUNT 4u
#define PROFILE_COUNT 5u
#define COMPLETIONS 1024u

static const size_t widths[WIDTH_COUNT] = {16u, 32u, 64u, 128u};
static const size_t key_lengths[PROFILE_COUNT] = {16u, 32u, 64u, 128u, 256u};
static uint64_t rng_state = state_SEED;

static uint64_t rng64(void)
{
    uint64_t x = rng_state;
    x ^= x >> 12; x ^= x << 25; x ^= x >> 27;
    rng_state = x;
    return x * UINT64_C(0x2545F4914F6CDD1D);
}

static void random_bytes(uint8_t *p, size_t n)
{
    for (size_t i = 0u; i < n; ++i) p[i] = (uint8_t)(rng64() >> 56);
}

static size_t words_for_key(size_t key_len)
{
    const size_t key_words = key_len / 4u;
    return key_words < 8u ? 16u : 2u * key_words;
}

static void hex_bytes(FILE *f, const uint8_t *p, size_t n)
{
    for (size_t i = 0u; i < n; ++i) (void)fprintf(f, "%02x", p[i]);
}

static void hex_words(FILE *f, const uint32_t *p, size_t n)
{
    for (size_t i = 0u; i < n; ++i) (void)fprintf(f, "%s%08" PRIx32, i == 0u ? "" : ";", p[i]);
}

static void store_le32_local(uint8_t p[4], uint32_t x)
{
    p[0] = (uint8_t)x; p[1] = (uint8_t)(x >> 8);
    p[2] = (uint8_t)(x >> 16); p[3] = (uint8_t)(x >> 24);
}

static uint32_t inverse_cell(uint32_t y, uint32_t b, uint32_t c)
{
    const uint32_t u = (uint32_t)((uint64_t)(b ^ c) * (uint64_t)MUL);
    const uint32_t v = u ^ (u >> 16);
    const uint32_t r = v & UINT32_C(31), q = (v >> 6) & UINT32_C(31);
    const uint32_t m = UINT32_C(0) - ((v >> 5) & UINT32_C(1));
    const uint32_t d = rol32((uint32_t)(v + c), q) ^ b;
    const uint32_t z = rol32(y, UINT32_C(0) - r) ^ (d & m);
    return (uint32_t)(z - (d & ~m));
}

static void inverse_permute(uint32_t *s, size_t n, uint32_t domain)
{
    const unsigned depth = log2_words(n);
    for (unsigned rev = 2u * depth; rev > 0u; --rev) {
        const unsigned stage = rev - 1u;
        const unsigned dim = permutation_dimension(stage, depth, domain);
        const size_t mask = (size_t)1u << dim;
        for (size_t cursor = n; cursor > 0u; --cursor) {
            const size_t i = cursor - 1u;
            if ((i & mask) != 0u) continue;
            const size_t j = i | mask;
            const uint32_t ci = domain + GAMMA * (uint32_t)(1u + n * stage + i);
            const uint32_t cj = domain + GAMMA * (uint32_t)(1u + n * stage + j);
            s[j] = inverse_cell(s[j], s[i], cj);
            s[i] = inverse_cell(s[i], s[j], ci);
        }
    }
}

static void bind_state(const uint8_t *key, size_t key_len,
                       const uint8_t *context, size_t context_len,
                       uint32_t *s)
{
    const size_t n = words_for_key(key_len);
    const size_t kw = key_len / 4u;
    for (size_t i = 0u; i < n; ++i) s[i] = GAMMA * (uint32_t)(i + 1u);
    for (size_t i = 0u; i < kw; ++i) s[i] ^= load_le32(key + 4u*i);
    s[n-1u] ^= (uint32_t)key_len;
    s[n-2u] ^= (uint32_t)context_len;
    permute(s, n, UINT32_C(0x494E4954));
    size_t off = 0u;
    while (context_len - off >= 32u) {
        for (size_t i = 0u; i < 8u; ++i) s[i] ^= load_le32(context + off + 4u*i);
        permute(s, n, UINT32_C(0x44415441));
        off += 32u;
    }
    uint8_t block[32] = {0u};
    const size_t rem = context_len - off;
    if (rem != 0u) memcpy(block, context + off, rem);
    block[rem] = UINT8_C(0x80);
    for (size_t i = 0u; i < 8u; ++i) s[i] ^= load_le32(block + 4u*i);
    permute(s, n, UINT32_C(0x46494E4C));
}

static void inject_counter(uint32_t *s, size_t n, uint64_t counter)
{
    s[n-2u] ^= (uint32_t)counter;
    s[n-1u] ^= (uint32_t)(counter >> 32);
}

static void full_output_state(const uint32_t *state, size_t n, uint64_t counter,
                              uint32_t *z)
{
    memcpy(z, state, n * sizeof(uint32_t));
    inject_counter(z, n, counter);
    permute(z, n, UINT32_C(0x4F555450));
}

static void extracted_output(const uint32_t *state, size_t n, uint64_t counter,
                             uint8_t out[32])
{
    uint32_t work[128];
    memcpy(work, state, n * sizeof(uint32_t));
    output_block_prefix(work, n, counter, out, 32u, 0);
}

static int fail(const char *test, uint64_t a, uint64_t b, uint64_t expected, uint64_t actual)
{
    (void)fprintf(stderr, "state_FAIL test=%s a=%" PRIu64 " b=%" PRIu64
                  " expected=%" PRIu64 " actual=%" PRIu64 " seed=0x%016" PRIx64 "\n",
                  test, a, b, expected, actual, state_SEED);
    return 0;
}

static int verify_reconstructions(const char *dir, uint64_t *total,
                                  uint64_t *distinct_candidates, uint64_t *actual_candidates,
                                  uint64_t *initial_matches, uint64_t *prediction_matches,
                                  uint64_t *sequence_matches)
{
    char path[4096], counts_path[4096], unexpected_path[4096], inputs_path[4096];
    (void)snprintf(path, sizeof path, "%s/state-state-reconstruction.csv", dir);
    (void)snprintf(counts_path, sizeof counts_path, "%s/state-preimage-counts.csv", dir);
    (void)snprintf(unexpected_path, sizeof unexpected_path, "%s/state-unexpected-matches.csv", dir);
    (void)snprintf(inputs_path, sizeof inputs_path, "%s/state-reconstruction-inputs.csv", dir);
    FILE *f = fopen(path, "w"), *cf = fopen(counts_path, "w"), *uf = fopen(unexpected_path, "w"),
         *inf = fopen(inputs_path, "w");
    if (!f || !cf || !uf || !inf) { perror("state reconstruction evidence"); return 0; }
    (void)fprintf(f, "words,completion,counter,hidden_completion_words,candidate_state_words,initial_output_match,first_state_equal,match_c1,match_c2,match_c3,match_max,complete_future_sequence_match\n");
    (void)fprintf(cf, "words,state_bits,visible_bits,preimage_exponent,preimage_expression\n");
    (void)fprintf(uf, "words,completion,candidate_state_hex,reproduced_counters\n");
    (void)fprintf(inf, "words,key_bytes,key_hex,context_hex,counter,context_bound_state,complete_output_state,visible_output_hex\n");
    for (unsigned wi = 0u; wi < WIDTH_COUNT; ++wi) {
        const size_t n = widths[wi];
        const size_t key_len = wi == 0u ? 32u : n * 2u;
        uint8_t key[256], context[32];
        random_bytes(key, key_len); random_bytes(context, sizeof context);
        uint32_t state[128];
        bind_state(key, key_len, context, sizeof context, state);
        const uint64_t counter = rng64();
        uint32_t original_z[128];
        full_output_state(state, n, counter, original_z);
        uint8_t observed[32];
        for (unsigned w = 0u; w < 8u; ++w) store_le32_local(observed + 4u*w, original_z[w]);
        (void)fprintf(inf, "%zu,%zu,", n, key_len); hex_bytes(inf, key, key_len);
        (void)fputc(',', inf); hex_bytes(inf, context, sizeof context);
        (void)fprintf(inf, ",%016" PRIx64 ",", counter);
        hex_words(inf, state, n); (void)fputc(',', inf); hex_words(inf, original_z, n);
        (void)fputc(',', inf); hex_bytes(inf, observed, sizeof observed); (void)fputc('\n', inf);
        const unsigned exponent = (unsigned)(32u*n - 256u);
        (void)fprintf(cf, "%zu,%zu,256,%u,2^%u\n", n, 32u*n, exponent, exponent);
        uint32_t candidates[COMPLETIONS][128];
        for (unsigned completion = 0u; completion < COMPLETIONS; ++completion) {
            uint32_t completed[128];
            memcpy(completed, original_z, n * sizeof(uint32_t));
            if (completion != 0u) {
                for (size_t w = 8u; w < n; ++w)
                    completed[w] = (uint32_t)(rng64() >> 32) ^ (uint32_t)(completion * UINT32_C(0x9E3779B9) + (uint32_t)w);
                completed[n-1u] = completion;
            }
            uint32_t inverse[128];
            memcpy(inverse, completed, n * sizeof(uint32_t));
            inverse_permute(inverse, n, UINT32_C(0x4F555450));
            inject_counter(inverse, n, counter);
            memcpy(candidates[completion], inverse, n * sizeof(uint32_t));
            ++*distinct_candidates;
            uint32_t check[128];
            full_output_state(inverse, n, counter, check);
            if (memcmp(check, completed, n*sizeof(uint32_t)) != 0)
                return fail("reconstruction_forward", n, completion, 0u, 1u);
            uint8_t visible[32];
            for (unsigned w = 0u; w < 8u; ++w) store_le32_local(visible + 4u*w, check[w]);
            if (memcmp(visible, observed, 32u) != 0)
                return fail("reconstruction_visible", n, completion, 0u, 1u);
            for (unsigned prev = 0u; prev < completion; ++prev)
                if (memcmp(candidates[prev], candidates[completion], n*sizeof(uint32_t)) == 0)
                    return fail("reconstruction_duplicate_candidate", n, completion, 0u, 1u);

            unsigned matches[4] = {0u,0u,0u,0u};
            const uint64_t future[4] = {1u,2u,3u,UINT64_MAX};
            int all = 1;
            for (unsigned k = 0u; k < 4u; ++k) {
                uint8_t candidate_out[32], original_out[32];
                extracted_output(inverse, n, future[k], candidate_out);
                extracted_output(state, n, future[k], original_out);
                matches[k] = (unsigned)(memcmp(candidate_out, original_out, 32u) == 0);
                if (!matches[k]) all = 0;
                if (matches[k]) ++*prediction_matches;
            }
            const int state_equal = memcmp(inverse, state, n*sizeof(uint32_t)) == 0;
            if (all) ++*sequence_matches;
            if (state_equal) ++*actual_candidates;
            ++*initial_matches;
            if (all && !state_equal) {
                for (unsigned k = 0u; k < 4u; ++k) {
                    uint32_t reproduced[128];
                    uint8_t expected[32];
                    full_output_state(inverse, n, future[k], reproduced);
                    for (unsigned w = 0u; w < 8u; ++w)
                        store_le32_local(expected + 4u*w, reproduced[w]);
                    uint8_t original_output[32];
                    extracted_output(state, n, future[k], original_output);
                    if (memcmp(expected, original_output, 32u) != 0)
                        return fail("unexpected_match_reproduction", n, completion, 1u, 0u);
                }
                (void)fprintf(uf, "%zu,%u,", n, completion); hex_words(uf, inverse, n);
                (void)fprintf(uf, ",1;2;3;18446744073709551615\n");
            }
            (void)fprintf(f, "%zu,%u,%016" PRIx64 ",", n, completion, counter);
            hex_words(f, completed + 8u, n-8u); (void)fputc(',', f);
            hex_words(f, inverse, n); (void)fprintf(f, ",1,%u,%u,%u,%u,%u,%u\n",
                (unsigned)state_equal, matches[0], matches[1], matches[2], matches[3], (unsigned)all);
            ++*total;
            if (completion == 0u && (!state_equal || !all))
                return fail("actual_state_prediction", n, completion, 1u, 0u);
        }
    }
    return fclose(f) == 0 && fclose(cf) == 0 && fclose(uf) == 0 && fclose(inf) == 0;
}

static int verify_restricted(const char *dir, uint64_t *counts,
                             uint64_t stage_counts[5][4],
                             uint64_t *original_retained,
                             uint64_t *prediction_matches,
                             uint64_t *unexpected_matches)
{
    char path[4096], setup_path[4096];
    (void)snprintf(path, sizeof path, "%s/state-restricted-candidates.csv", dir);
    (void)snprintf(setup_path, sizeof setup_path, "%s/state-restricted-inputs.csv", dir);
    FILE *f = fopen(path, "w"), *sf = fopen(setup_path, "w");
    if (!f || !sf) { perror("state restricted evidence"); return 0; }
    (void)fprintf(f, "profile_bytes,unknown_bits,candidate_index,selected_bits,state_equal,pass_counter0,pass_counter1,pass_counter2,predict_counter3\n");
    (void)fprintf(sf, "profile_bytes,key_hex,context_hex,selected_hidden_bit_positions,original_full_z,counter0_output,counter1_output,counter2_output,counter3_output\n");
    for (unsigned pi = 0u; pi < PROFILE_COUNT; ++pi) {
        const size_t key_len = key_lengths[pi], n = words_for_key(key_len);
        uint8_t key[256], context[32], outputs[4][32];
        random_bytes(key, key_len); random_bytes(context, sizeof context);
        uint32_t state[128], full0[128];
        bind_state(key, key_len, context, sizeof context, state);
        for (unsigned c = 0u; c < 4u; ++c) extracted_output(state, n, c, outputs[c]);
        full_output_state(state, n, 0u, full0);
        uint8_t full0_visible[32];
        for (unsigned w = 0u; w < 8u; ++w) store_le32_local(full0_visible + 4u*w, full0[w]);
        if (memcmp(full0_visible, outputs[0], 32u) != 0)
            return fail("restricted_initial_output_setup", key_len, 0u, 1u, 0u);
        for (unsigned unknown_index = 0u; unknown_index < 2u; ++unknown_index) {
            const unsigned unknown = unknown_index == 0u ? 8u : 16u;
            const uint32_t candidates = UINT32_C(1) << unknown;
            unsigned selected[16];
            for (unsigned j = 0u; j < unknown; ++j) selected[j] = 8u * 32u + j;
            (void)fprintf(sf, "%zu,", key_len); hex_bytes(sf, key, key_len);
            (void)fputc(',', sf); hex_bytes(sf, context, sizeof context); (void)fputc(',', sf);
            for (unsigned j = 0u; j < unknown; ++j) (void)fprintf(sf, "%s%u", j ? ";" : "", selected[j]);
            (void)fputc(',', sf); hex_words(sf, full0, n);
            for (unsigned c = 0u; c < 4u; ++c) { (void)fputc(',', sf); hex_bytes(sf, outputs[c], 32u); }
            (void)fputc('\n', sf);
            for (uint32_t candidate_index = 0u; candidate_index < candidates; ++candidate_index) {
                uint32_t completed[128];
                memcpy(completed, full0, n*sizeof(uint32_t));
                for (unsigned j = 0u; j < unknown; ++j) {
                    const uint32_t mask = UINT32_C(1) << (selected[j] & 31u);
                    if ((candidate_index & (UINT32_C(1) << j)) != 0u) completed[selected[j] >> 5] |= mask;
                    else completed[selected[j] >> 5] &= ~mask;
                }
                uint32_t candidate_state[128];
                memcpy(candidate_state, completed, n*sizeof(uint32_t));
                inverse_permute(candidate_state, n, UINT32_C(0x4F555450));
                uint32_t forward_check[128];
                full_output_state(candidate_state, n, 0u, forward_check);
                if (memcmp(forward_check, completed, n*sizeof(uint32_t)) != 0)
                    return fail("restricted_reconstruction_forward", key_len, candidate_index, 0u, 1u);
                const int state_equal = memcmp(candidate_state, state, n*sizeof(uint32_t)) == 0;
                uint8_t visible0[32];
                for (unsigned w = 0u; w < 8u; ++w) store_le32_local(visible0 + 4u*w, forward_check[w]);
                const int pass0 = memcmp(visible0, outputs[0], sizeof visible0) == 0;
                if (!pass0) return fail("restricted_counter0", key_len, candidate_index, 1u, 0u);
                ++stage_counts[unknown_index][0];
                uint8_t out1[32];
                extracted_output(candidate_state, n, 1u, out1);
                const int pass1 = memcmp(out1, outputs[1], 32u) == 0;
                if (pass1) ++stage_counts[unknown_index][1];
                int pass2 = 0, pass3 = 0;
                uint8_t out2[32], out3[32];
                if (pass1) {
                    extracted_output(candidate_state, n, 2u, out2);
                    pass2 = memcmp(out2, outputs[2], 32u) == 0;
                    if (pass2) ++stage_counts[unknown_index][2];
                }
                if (pass2) {
                    extracted_output(candidate_state, n, 3u, out3);
                    pass3 = memcmp(out3, outputs[3], 32u) == 0;
                    if (pass3) ++stage_counts[unknown_index][3];
                    if (pass3 && !state_equal) ++*unexpected_matches;
                    if (pass3) ++*prediction_matches;
                }
                if (state_equal) {
                    ++*original_retained;
                    if (!pass1 || !pass2 || !pass3)
                        return fail("original_restricted_candidate", key_len, unknown, 1u, 0u);
                }
                (void)fprintf(f, "%zu,%u,%u,%u,%u,%u,%u,%u,%u\n",
                    key_len, unknown, candidate_index, candidate_index, (unsigned)state_equal,
                    (unsigned)pass0, (unsigned)pass1, (unsigned)pass2, (unsigned)pass3);
                ++*counts;
            }
        }
    }
    return fclose(f) == 0 && fclose(sf) == 0;
}

static int verify_translation(const char *dir, uint64_t *count)
{
    char path[4096];
    (void)snprintf(path, sizeof path, "%s/state-counter-translation.csv", dir);
    FILE *f = fopen(path, "w");
    if (!f) return 0;
    (void)fprintf(f, "words,case,state_hex,a,b,a_xor_b,full_state_equal,output_equal,output_hex\n");
    static const uint64_t edge[8] = {
        UINT64_C(0), UINT64_MAX, UINT64_C(0xAAAAAAAAAAAAAAAA),
        UINT64_C(0x5555555555555555), UINT64_C(0xFFFFFFFF),
        UINT64_C(0x100000000), UINT64_C(0xFFFFFFFF00000000),
        UINT64_C(0x100000001)
    };
    for (unsigned wi = 0u; wi < WIDTH_COUNT; ++wi) {
        const size_t n = widths[wi];
        for (unsigned sample = 0u; sample < 4096u; ++sample) {
            uint32_t state[128], left_state[128], right_state[128], left_z[128], right_z[128];
            for (size_t w = 0u; w < n; ++w) state[w] = (uint32_t)rng64();
            const uint64_t a = sample < 8u ? edge[sample] : rng64();
            const uint64_t b = sample < 8u ? edge[(sample+3u)&7u] : rng64();
            memcpy(left_state, state, n*sizeof(uint32_t));
            memcpy(right_state, state, n*sizeof(uint32_t));
            inject_counter(left_state, n, a);
            uint32_t composed_injection[128];
            memcpy(composed_injection, left_state, n*sizeof(uint32_t));
            inject_counter(composed_injection, n, b);
            inject_counter(right_state, n, a ^ b);
            if (memcmp(composed_injection, right_state, n*sizeof(uint32_t)) != 0)
                return fail("counter_injection_algebra", wi, sample, 0u, 1u);
            full_output_state(left_state, n, b, left_z);
            full_output_state(state, n, a ^ b, right_z);
            const int equal = memcmp(left_z, right_z, n*sizeof(uint32_t)) == 0;
            if (!equal) return fail("counter_translation_full_state", wi, sample, 1u, 0u);
            uint8_t out[32], other[32];
            for (unsigned w = 0u; w < 8u; ++w) {
                store_le32_local(out + 4u*w, left_z[w]);
                store_le32_local(other + 4u*w, right_z[w]);
            }
            if (memcmp(out, other, sizeof out) != 0)
                return fail("counter_translation_output", wi, sample, 1u, 0u);
            uint8_t extracted_left[32], extracted_right[32];
            extracted_output(left_state, n, b, extracted_left);
            extracted_output(state, n, a ^ b, extracted_right);
            if (memcmp(extracted_left, out, 32u) != 0 || memcmp(extracted_right, other, 32u) != 0)
                return fail("counter_translation_extraction", wi, sample, 1u, 0u);
            (void)fprintf(f, "%zu,%u,", n, sample); hex_words(f, state, n);
            (void)fprintf(f, ",%016" PRIx64 ",%016" PRIx64 ",%016" PRIx64 ",1,1,",
                          a, b, a^b); hex_bytes(f, out, sizeof out); (void)fputc('\n', f);
            ++*count;
        }
    }
    return fclose(f) == 0;
}

int main(int argc, char **argv)
{
    if (argc != 2) { (void)fprintf(stderr, "usage: test_state evidence-directory\n"); return EXIT_FAILURE; }
    uint64_t reconstructions = 0u, distinct = 0u, actual_candidates = 0u;
    uint64_t initial_matches = 0u, predictions = 0u, sequences = 0u;
    if (!verify_reconstructions(argv[1], &reconstructions, &distinct, &actual_candidates,
                                 &initial_matches, &predictions, &sequences))
        return EXIT_FAILURE;
    uint64_t restricted = 0u, filter_counts[5][4] = {{0u}}, original_retained = 0u;
    uint64_t restricted_predictions = 0u, unexpected = 0u;
    if (!verify_restricted(argv[1], &restricted, filter_counts, &original_retained,
                           &restricted_predictions, &unexpected)) return EXIT_FAILURE;
    uint64_t translations = 0u;
    if (!verify_translation(argv[1], &translations)) return EXIT_FAILURE;
    (void)printf("state_RECONSTRUCTIONS cases=%" PRIu64 " distinct_candidates=%" PRIu64
                 " actual_state_candidates=%" PRIu64 " initial_output_matches=%" PRIu64
                 " future_output_matches=%" PRIu64 " complete_sequences=%" PRIu64 "\n",
                 reconstructions, distinct, actual_candidates, initial_matches, predictions, sequences);
    (void)printf("state_RESTRICTED candidates=%" PRIu64 " original_retained=%" PRIu64
                 " unknown8_after0=%" PRIu64 " after1=%" PRIu64 " after2=%" PRIu64 " after3=%" PRIu64
                 " unknown16_after0=%" PRIu64 " after1=%" PRIu64 " after2=%" PRIu64 " after3=%" PRIu64
                 " unexpected=%" PRIu64 "\n", restricted, original_retained,
                 filter_counts[0][0], filter_counts[0][1], filter_counts[0][2], filter_counts[0][3],
                 filter_counts[1][0], filter_counts[1][1], filter_counts[1][2], filter_counts[1][3], unexpected);
    (void)printf("state_TRANSLATIONS cases=%" PRIu64 "\n", translations);
    return EXIT_SUCCESS;
}

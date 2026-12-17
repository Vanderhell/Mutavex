#include <inttypes.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define mutavex_derive related_derive
#include "../src/mutavex.c"
#undef mutavex_derive

#define related_SEED UINT64_C(0xE140C0DE20261214)
#define TRACE_STAGES 5u
#define PROFILE_COUNT 5u
#define CONTEXT_COUNT 4u
#define MOD_SINGLE 0u
#define MOD_COMPLEMENT 1u
#define MOD_AA 2u
#define MOD_55 3u
#define MOD_HIGHBIT 4u
#define MOD_ADD1 5u
#define MOD_ROTATE 6u
#define MOD_REVERSE 7u
#define MOD_KIND_COUNT 8u

static const size_t key_lengths[PROFILE_COUNT] = {16u, 32u, 64u, 128u, 256u};
static const size_t context_lengths[CONTEXT_COUNT] = {0u, 8u, 24u, 32u};
static uint64_t rng_state = related_SEED;

typedef struct {
    size_t words;
    uint32_t state[TRACE_STAGES][128];
    uint8_t output[32];
} trace_result;

typedef struct {
    uint8_t difference[32];
    uint64_t pair_id;
    uint8_t context_index;
} differential_entry;

static uint64_t rng64(void)
{
    uint64_t x = rng_state;
    x ^= x >> 12;
    x ^= x << 25;
    x ^= x >> 27;
    rng_state = x;
    return x * UINT64_C(0x2545F4914F6CDD1D);
}

static void random_bytes(uint8_t *p, size_t n)
{
    for (size_t i = 0u; i < n; ++i) p[i] = (uint8_t)(rng64() >> 56);
}

static void hex_write(FILE *f, const uint8_t *p, size_t n)
{
    for (size_t i = 0u; i < n; ++i) (void)fprintf(f, "%02x", p[i]);
}

static int fail(const char *test, uint64_t a, uint64_t b, uint64_t c,
                uint64_t expected, uint64_t actual)
{
    (void)fprintf(stderr,
        "related_FAIL test=%s a=%" PRIu64 " b=%" PRIu64 " c=%" PRIu64
        " expected=%" PRIu64 " actual=%" PRIu64 " seed=0x%016" PRIx64 "\n",
        test, a, b, c, expected, actual, related_SEED);
    return 0;
}

static void store_le32_local(uint8_t out[4], uint32_t x)
{
    out[0] = (uint8_t)x;
    out[1] = (uint8_t)(x >> 8);
    out[2] = (uint8_t)(x >> 16);
    out[3] = (uint8_t)(x >> 24);
}

static uint32_t load_le32_local(const uint8_t in[4])
{
    return (uint32_t)in[0] | ((uint32_t)in[1] << 8) |
           ((uint32_t)in[2] << 16) | ((uint32_t)in[3] << 24);
}

static size_t words_for_key(size_t key_len)
{
    const size_t key_words = key_len / 4u;
    return key_words < 8u ? 16u : 2u * key_words;
}

static int derive_trace(const uint8_t *key, size_t key_len,
                        const uint8_t *context, size_t context_len,
                        trace_result *trace)
{
    const size_t n = words_for_key(key_len);
    const size_t key_words = key_len / 4u;
    trace->words = n;
    uint32_t *s = trace->state[0];
    for (size_t i = 0u; i < n; ++i) s[i] = GAMMA * (uint32_t)(i + 1u);
    for (size_t i = 0u; i < key_words; ++i) s[i] ^= load_le32(key + 4u * i);
    s[n - 1u] ^= (uint32_t)key_len;
    s[n - 2u] ^= (uint32_t)context_len;
    permute(s, n, UINT32_C(0x494E4954));
    memcpy(trace->state[1], s, n * sizeof(uint32_t));

    size_t offset = 0u;
    while (context_len - offset >= 32u) {
        for (size_t i = 0u; i < 8u; ++i)
            s[i] ^= load_le32(context + offset + 4u * i);
        permute(s, n, UINT32_C(0x44415441));
        offset += 32u;
    }
    memcpy(trace->state[2], s, n * sizeof(uint32_t));
    uint8_t pad[32] = {0u};
    const size_t rem = context_len - offset;
    if (rem != 0u) memcpy(pad, context + offset, rem);
    pad[rem] = UINT8_C(0x80);
    for (size_t i = 0u; i < 8u; ++i) s[i] ^= load_le32(pad + 4u * i);
    permute(s, n, UINT32_C(0x46494E4C));
    memcpy(trace->state[3], s, n * sizeof(uint32_t));

    uint32_t first_out[128];
    memcpy(first_out, s, n * sizeof(uint32_t));
    for (unsigned stage = 0u; stage < log2_words(n); ++stage)
        permute_stage_scalar(first_out, n, UINT32_C(0x4F555450), stage, stage);
    memcpy(trace->state[4], first_out, n * sizeof(uint32_t));
    return related_derive(key, key_len, context, context_len,
                         trace->output, sizeof trace->output) ? 1 : 0;
}

static void state_metrics(const uint32_t *a, const uint32_t *b, size_t n,
                          uint32_t diff[128], unsigned *affected,
                          unsigned *identical, unsigned *hamming)
{
    *affected = 0u;
    *identical = 0u;
    *hamming = 0u;
    for (size_t i = 0u; i < n; ++i) {
        diff[i] = a[i] ^ b[i];
        if (diff[i] != 0u) ++*affected;
        else ++*identical;
        uint32_t x = diff[i];
        while (x != 0u) { x &= x - UINT32_C(1); ++*hamming; }
    }
}

static unsigned output_metrics(const uint8_t a[32], const uint8_t b[32],
                               uint8_t diff[32], unsigned *affected_words,
                               unsigned *hamming)
{
    unsigned changed = 0u;
    *affected_words = 0u;
    *hamming = 0u;
    for (unsigned i = 0u; i < 32u; ++i) {
        diff[i] = a[i] ^ b[i];
        if (diff[i] != 0u) ++changed;
        uint32_t x = diff[i];
        while (x != 0u) { x &= x - UINT32_C(1); ++*hamming; }
    }
    for (unsigned w = 0u; w < 8u; ++w)
        if (diff[4u*w] | diff[4u*w+1u] | diff[4u*w+2u] | diff[4u*w+3u]) ++*affected_words;
    return changed;
}

static int write_state_record(FILE *index_file, FILE *binary_file,
                              uint64_t pair_id, unsigned context_index,
                              const trace_result *a, const trace_result *b)
{
    const long offset = ftell(binary_file);
    if (offset < 0) return 0;
    uint32_t diff[128];
    (void)fprintf(index_file, "%" PRIu64 ",%u,%zu,%ld", pair_id, context_index,
                  a->words, offset);
    for (unsigned phase = 0u; phase < TRACE_STAGES; ++phase) {
        unsigned affected, identical, hamming;
        state_metrics(a->state[phase], b->state[phase], a->words,
                      diff, &affected, &identical, &hamming);
        (void)fprintf(index_file, ",%u,%u,%u", affected, identical, hamming);
        for (size_t i = 0u; i < a->words; ++i) {
            uint8_t le[4];
            store_le32_local(le, diff[i]);
            if (fwrite(le, 1u, sizeof le, binary_file) != sizeof le) return 0;
        }
    }
    (void)fputc('\n', index_file);
    return ferror(index_file) == 0 && ferror(binary_file) == 0;
}

static void make_contexts(uint8_t contexts[4][32])
{
    for (unsigned c = 0u; c < CONTEXT_COUNT; ++c) {
        random_bytes(contexts[c], 32u);
        if (context_lengths[c] != 0u) contexts[c][0] = 0u;
    }
}

static void modify_key(uint8_t *out, const uint8_t *key, size_t len,
                       unsigned kind, unsigned bit)
{
    memcpy(out, key, len);
    const size_t word_count = len / 4u;
    switch (kind) {
    case MOD_SINGLE: out[bit >> 3] ^= (uint8_t)(1u << (bit & 7u)); break;
    case MOD_COMPLEMENT:
        for (size_t i = 0u; i < len; ++i) out[i] = (uint8_t)~out[i];
        break;
    case MOD_AA:
        for (size_t i = 0u; i < len; ++i) out[i] ^= UINT8_C(0xAA);
        break;
    case MOD_55:
        for (size_t i = 0u; i < len; ++i) out[i] ^= UINT8_C(0x55);
        break;
    case MOD_HIGHBIT:
        for (size_t w = 0u; w < word_count; ++w) out[4u*w+3u] ^= UINT8_C(0x80);
        break;
    case MOD_ADD1:
        for (size_t w = 0u; w < word_count; ++w)
            store_le32_local(out + 4u*w, load_le32_local(key + 4u*w) + UINT32_C(1));
        break;
    case MOD_ROTATE:
        for (size_t w = 0u; w < word_count; ++w)
            memcpy(out + 4u*w, key + 4u*((w + 1u) % word_count), 4u);
        break;
    case MOD_REVERSE:
        for (size_t w = 0u; w < word_count; ++w)
            memcpy(out + 4u*w, key + 4u*(word_count - 1u - w), 4u);
        break;
    default: break;
    }
}

static int compare_entry(const void *va, const void *vb)
{
    const differential_entry *a = (const differential_entry *)va;
    const differential_entry *b = (const differential_entry *)vb;
    const int c = memcmp(a->difference, b->difference, 32u);
    if (c != 0) return c;
    if (a->pair_id < b->pair_id) return -1;
    if (a->pair_id > b->pair_id) return 1;
    return (int)a->context_index - (int)b->context_index;
}

static void record_delta(differential_entry *entries, size_t *count,
                         const uint8_t difference[32], uint64_t pair_id,
                         unsigned context_index)
{
    memcpy(entries[*count].difference, difference, 32u);
    entries[*count].pair_id = pair_id;
    entries[*count].context_index = (uint8_t)context_index;
    ++*count;
}

static void set_bit(uint8_t *data, unsigned bit)
{
    data[bit >> 3] |= (uint8_t)(1u << (bit & 7u));
}

static int run_related(const char *dir, FILE *repro_file,
                       differential_entry *entries, size_t *entry_count,
                       uint64_t *pair_counter, uint64_t *single_pairs,
                       uint64_t *structured_pairs, uint64_t *identical_pairs,
                       uint64_t *output_collisions, uint64_t *within_repeats,
                       uint64_t *state_invariant_checks)
{
    char keys_path[4096], pairs_path[4096], states_path[4096], state_bin_path[4096], contexts_path[4096];
    (void)snprintf(keys_path, sizeof keys_path, "%s/related-related-keys.csv", dir);
    (void)snprintf(pairs_path, sizeof pairs_path, "%s/related-related-output-differences.csv", dir);
    (void)snprintf(states_path, sizeof states_path, "%s/related-related-state-index.csv", dir);
    (void)snprintf(state_bin_path, sizeof state_bin_path, "%s/related-related-state-xors.bin", dir);
    (void)snprintf(contexts_path, sizeof contexts_path, "%s/related-contexts.csv", dir);
    FILE *kf = fopen(keys_path, "w"), *pf = fopen(pairs_path, "w"),
         *sf = fopen(states_path, "w"), *bf = fopen(state_bin_path, "wb"), *cf = fopen(contexts_path, "w");
    if (!kf || !pf || !sf || !bf || !cf) { perror("related related evidence"); return 0; }
    (void)fprintf(kf, "pair_id,profile_bytes,baseline_index,modification_kind,bit_index,baseline_key_hex,modified_key_hex\n");
    (void)fprintf(pf, "pair_id,profile_bytes,baseline_index,kind,bit_index,context_index,context_length,context_hex,output_xor_hex,affected_output_bytes,affected_output_words,hamming,complete_zero\n");
    (void)fprintf(sf, "pair_id,context_index,words,binary_offset,preinit_affected,preinit_identical,preinit_hamming,after_init_affected,after_init_identical,after_init_hamming,after_absorption_affected,after_absorption_identical,after_absorption_hamming,after_final_affected,after_final_identical,after_final_hamming,first_out_affected,first_out_identical,first_out_hamming\n");
    (void)fprintf(cf, "profile_bytes,baseline_index,context_index,context_length,context_hex\n");

    for (unsigned pi = 0u; pi < PROFILE_COUNT; ++pi) {
        const size_t len = key_lengths[pi];
        const unsigned bit_count = (unsigned)(len * 8u);
        for (unsigned baseline_index = 0u; baseline_index < 4u; ++baseline_index) {
            uint8_t baseline[256], contexts[4][32];
            random_bytes(baseline, len);
            make_contexts(contexts);
            trace_result baseline_traces[4];
            for (unsigned ci = 0u; ci < 4u; ++ci) {
                (void)fprintf(cf, "%zu,%u,%u,%zu,", len, baseline_index, ci, context_lengths[ci]);
                hex_write(cf, contexts[ci], context_lengths[ci]); (void)fputc('\n', cf);
                if (!derive_trace(baseline, len, contexts[ci], context_lengths[ci], &baseline_traces[ci])) return 0;
            }
            for (unsigned kind = 0u; kind < MOD_KIND_COUNT; ++kind) {
                const unsigned variants = kind == MOD_SINGLE ? bit_count : 1u;
                for (unsigned bit = 0u; bit < variants; ++bit) {
                    uint8_t modified[256];
                    modify_key(modified, baseline, len, kind, bit);
                    if (memcmp(baseline, modified, len) == 0) {
                        ++*identical_pairs;
                        continue;
                    }
                    const uint64_t pair_id = ++*pair_counter;
                    if (kind == MOD_SINGLE) ++*single_pairs; else ++*structured_pairs;
                    (void)fprintf(kf, "%" PRIu64 ",%zu,%u,%u,%u,",
                                  pair_id, len, baseline_index, kind,
                                  kind == MOD_SINGLE ? bit : UINT32_MAX);
                    hex_write(kf, baseline, len); (void)fputc(',', kf);
                    hex_write(kf, modified, len); (void)fputc('\n', kf);
                    uint8_t pair_diffs[4][32];
                    for (unsigned ci = 0u; ci < 4u; ++ci) {
                        trace_result changed_trace;
                        if (!derive_trace(modified, len, contexts[ci], context_lengths[ci], &changed_trace)) return 0;
                        ++*state_invariant_checks;
                        if (memcmp(baseline_traces[ci].state[3], changed_trace.state[3],
                                   baseline_traces[ci].words * sizeof(uint32_t)) == 0)
                            return fail("related_context_state_collision", pair_id, ci, len, 0u, 1u);
                        if (!write_state_record(sf, bf, pair_id, ci, &baseline_traces[ci], &changed_trace)) return 0;
                        uint8_t delta[32]; unsigned affected_words, hamming;
                        const unsigned changed_bytes = output_metrics(baseline_traces[ci].output,
                            changed_trace.output, delta, &affected_words, &hamming);
                        memcpy(pair_diffs[ci], delta, 32u);
                        const int zero = changed_bytes == 0u;
                        if (zero) ++*output_collisions;
                        (void)fprintf(pf, "%" PRIu64 ",%zu,%u,%u,%u,%u,%zu,",
                                      pair_id, len, baseline_index, kind,
                                      kind == MOD_SINGLE ? bit : UINT32_MAX,
                                      ci, context_lengths[ci]);
                        hex_write(pf, contexts[ci], context_lengths[ci]); (void)fputc(',', pf);
                        hex_write(pf, delta, sizeof delta);
                        (void)fprintf(pf, ",%u,%u,%u,%u\n", changed_bytes, affected_words,
                                      hamming, (unsigned)zero);
                        record_delta(entries, entry_count, delta, pair_id, ci);
                    }
                    for (unsigned a = 0u; a < 4u; ++a) for (unsigned b = a + 1u; b < 4u; ++b) {
                        if (memcmp(pair_diffs[a], pair_diffs[b], 32u) == 0) {
                            ++*within_repeats;
                            (void)fprintf(repro_file, "within_context_differential,%" PRIu64 ",%u,%u,",
                                          pair_id, a, b);
                            hex_write(repro_file, pair_diffs[a], 32u); (void)fputc('\n', repro_file);
                        }
                    }
                }
            }
        }
    }
    const int ok = !ferror(kf) && !ferror(pf) && !ferror(sf) && !ferror(bf) && !ferror(cf);
    (void)fclose(kf); (void)fclose(pf); (void)fclose(sf); (void)fclose(bf); (void)fclose(cf);
    return ok;
}

static void reproduce_duplicate_differentials(differential_entry *entries, size_t count,
                                              FILE *repro_file)
{
    qsort(entries, count, sizeof *entries, compare_entry);
    uint64_t groups = 0u, cross_pairs = 0u;
    for (size_t i = 0u; i < count;) {
        size_t end = i + 1u;
        while (end < count && memcmp(entries[i].difference, entries[end].difference, 32u) == 0) ++end;
        int distinct_pair = 0;
        for (size_t a = i + 1u; a < end; ++a)
            if (entries[a].pair_id != entries[i].pair_id) { distinct_pair = 1; break; }
        if (end - i > 1u) ++groups;
        if (distinct_pair) {
            ++cross_pairs;
            (void)fprintf(repro_file, "cross_pair_repeated_differential,%" PRIu64 ",%u,%" PRIu64 ",%u,",
                          entries[i].pair_id, entries[i].context_index,
                          entries[end-1u].pair_id, entries[end-1u].context_index);
            hex_write(repro_file, entries[i].difference, 32u); (void)fputc('\n', repro_file);
        }
        i = end;
    }
    (void)printf("related_DIFF_SCAN values=%zu duplicate_groups=%" PRIu64
                 " cross_pair_repeats=%" PRIu64 "\n", count, groups, cross_pairs);
}

static int verify_mixed_derivatives(const char *dir, FILE *repro_file,
                                    uint64_t *derivative_count,
                                    uint64_t *zero_count, uint64_t *repeat_count)
{
    char path[4096];
    (void)snprintf(path, sizeof path, "%s/related-mixed-derivatives.csv", dir);
    FILE *f = fopen(path, "w");
    if (!f) { perror(path); return 0; }
    (void)fprintf(f, "profile_bytes,key_bit,context_bit,key_hex,context_hex,derivative_hex,hamming,complete_zero\n");
    static const unsigned positions[8] = {0u,7u,31u,32u,63u,127u,191u,255u};
    differential_entry *entries = (differential_entry *)calloc(65536u, sizeof *entries);
    if (!entries) { (void)fclose(f); return 0; }
    size_t entry_count = 0u;
    for (unsigned pi = 0u; pi < PROFILE_COUNT; ++pi) {
        const size_t len = key_lengths[pi];
        uint8_t key[256], context[32], out_base[32], out_context[8][32];
        random_bytes(key, len); random_bytes(context, sizeof context);
        for (unsigned j = 0u; j < 8u; ++j)
            context[positions[j] >> 3] &= (uint8_t)~(uint8_t)(1u << (positions[j] & 7u));
        if (!related_derive(key, len, context, sizeof context, out_base, sizeof out_base)) return 0;
        for (unsigned j = 0u; j < 8u; ++j) {
            uint8_t cprime[32]; memcpy(cprime, context, sizeof cprime); set_bit(cprime, positions[j]);
            if (!related_derive(key, len, cprime, sizeof cprime, out_context[j], sizeof out_context[j])) return 0;
        }
        const unsigned bits = (unsigned)(len * 8u);
        for (unsigned bit = 0u; bit < bits; ++bit) {
            uint8_t modified[256], out_key[32];
            memcpy(modified, key, len); modified[bit >> 3] ^= (uint8_t)(1u << (bit & 7u));
            if (!related_derive(modified, len, context, sizeof context, out_key, sizeof out_key)) return 0;
            for (unsigned j = 0u; j < 8u; ++j) {
                uint8_t cprime[32], cross[32], derivative[32];
                memcpy(cprime, context, sizeof cprime); set_bit(cprime, positions[j]);
                if (!related_derive(modified, len, cprime, sizeof cprime, cross, sizeof cross)) return 0;
                unsigned hamming = 0u;
                for (unsigned b = 0u; b < 32u; ++b) {
                    derivative[b] = out_base[b] ^ out_key[b] ^ out_context[j][b] ^ cross[b];
                    uint32_t x = derivative[b];
                    while (x != 0u) { x &= x - UINT32_C(1); ++hamming; }
                }
                const int zero = hamming == 0u;
                if (zero) ++*zero_count;
                (void)fprintf(f, "%zu,%u,%u,", len, bit, positions[j]);
                hex_write(f, key, len); (void)fputc(',', f); hex_write(f, context, sizeof context);
                (void)fputc(',', f); hex_write(f, derivative, sizeof derivative);
                (void)fprintf(f, ",%u,%u\n", hamming, (unsigned)zero);
                record_delta(entries, &entry_count, derivative, *derivative_count, j);
                ++*derivative_count;
            }
        }
    }
    qsort(entries, entry_count, sizeof *entries, compare_entry);
    for (size_t i = 1u; i < entry_count; ++i) {
        if (memcmp(entries[i-1u].difference, entries[i].difference, 32u) == 0 &&
            entries[i-1u].pair_id != entries[i].pair_id) {
            ++*repeat_count;
            (void)fprintf(repro_file, "mixed_repeated_derivative,%" PRIu64 ",%u,%" PRIu64 ",%u,",
                          entries[i-1u].pair_id, entries[i-1u].context_index,
                          entries[i].pair_id, entries[i].context_index);
            hex_write(repro_file, entries[i].difference, 32u); (void)fputc('\n', repro_file);
        }
    }
    free(entries);
    return fclose(f) == 0;
}

static void make_extension(uint8_t *out, const uint8_t *source,
                           size_t source_len, unsigned extension)
{
    const size_t target_len = source_len * 2u;
    if (extension == 0u) {
        memset(out, 0, target_len); memcpy(out, source, source_len);
    } else if (extension == 1u) {
        memset(out, 0xFF, target_len); memcpy(out, source, source_len);
    } else if (extension == 2u) {
        for (size_t i = 0u; i < target_len; ++i) out[i] = source[i % source_len];
    } else {
        memcpy(out, source, source_len);
        for (size_t i = 0u; i < source_len; ++i) out[source_len+i] = (uint8_t)~source[i];
    }
}

static int verify_cross_profiles(const char *dir, uint64_t *comparisons,
                                 uint64_t *state_checks, uint64_t *collisions)
{
    char path[4096];
    (void)snprintf(path, sizeof path, "%s/related-cross-profiles.csv", dir);
    FILE *f = fopen(path, "w");
    if (!f) return 0;
    (void)fprintf(f, "source_bytes,target_bytes,baseline_index,extension,source_key_hex,target_key_hex,context_hex,output_xor_hex,output_hamming,state_equal\n");
    for (unsigned pi = 0u; pi + 1u < PROFILE_COUNT; ++pi) {
        const size_t source_len = key_lengths[pi], target_len = key_lengths[pi+1u];
        for (unsigned sample = 0u; sample < 256u; ++sample) {
            uint8_t source[256], context[32], source_out[32];
            random_bytes(source, source_len); random_bytes(context, sizeof context);
            if (!related_derive(source, source_len, context, sizeof context, source_out, sizeof source_out)) return 0;
            trace_result source_trace;
            if (pi == 0u && !derive_trace(source, source_len, context, sizeof context, &source_trace)) return 0;
            for (unsigned extension = 0u; extension < 4u; ++extension) {
                uint8_t target[256], target_out[32], delta[32]; unsigned words, hamming;
                make_extension(target, source, source_len, extension);
                if (!related_derive(target, target_len, context, sizeof context, target_out, sizeof target_out)) return 0;
                (void)output_metrics(source_out, target_out, delta, &words, &hamming);
                const int collision = hamming == 0u;
                if (collision) ++*collisions;
                int state_equal = 0;
                if (pi == 0u) {
                    trace_result target_trace;
                    if (!derive_trace(target, target_len, context, sizeof context, &target_trace)) return 0;
                    state_equal = memcmp(source_trace.state[3], target_trace.state[3], 16u*sizeof(uint32_t)) == 0;
                    ++*state_checks;
                    if (state_equal) return fail("cross_extension_state_collision", sample, extension, 0u, 0u, 1u);
                }
                (void)fprintf(f, "%zu,%zu,%u,%u,", source_len, target_len, sample, extension);
                hex_write(f, source, source_len); (void)fputc(',', f); hex_write(f, target, target_len);
                (void)fputc(',', f); hex_write(f, context, sizeof context); (void)fputc(',', f);
                hex_write(f, delta, sizeof delta); (void)fprintf(f, ",%u,%u\n", hamming, (unsigned)state_equal);
                ++*comparisons;
            }
        }
    }
    return fclose(f) == 0;
}

int main(int argc, char **argv)
{
    if (argc != 2) { (void)fprintf(stderr, "usage: test_related evidence-directory\n"); return EXIT_FAILURE; }
    const size_t max_entries = 1100000u;
    differential_entry *related_entries = (differential_entry *)malloc(max_entries * sizeof *related_entries);
    if (!related_entries) return EXIT_FAILURE;
    char repro_path[4096];
    (void)snprintf(repro_path, sizeof repro_path, "%s/related-reproductions.csv", argv[1]);
    FILE *repro = fopen(repro_path, "w");
    if (!repro) { free(related_entries); return EXIT_FAILURE; }
    (void)fprintf(repro, "finding,first_pair,first_context,second_pair,second_context,differential_hex\n");
    size_t related_count = 0u;
    uint64_t pair_id = 0u, single_pairs = 0u, structured_pairs = 0u,
             identical_pairs = 0u, output_collisions = 0u, within_repeats = 0u,
             state_checks = 0u;
    if (!run_related(argv[1], repro, related_entries, &related_count, &pair_id,
                     &single_pairs, &structured_pairs, &identical_pairs,
                     &output_collisions, &within_repeats, &state_checks)) {
        (void)fclose(repro); free(related_entries); return EXIT_FAILURE;
    }
    reproduce_duplicate_differentials(related_entries, related_count, repro);
    uint64_t mixed_count = 0u, mixed_zero = 0u, mixed_repeat = 0u;
    if (!verify_mixed_derivatives(argv[1], repro, &mixed_count, &mixed_zero, &mixed_repeat)) {
        (void)fclose(repro); free(related_entries); return EXIT_FAILURE;
    }
    uint64_t cross_count = 0u, cross_state_checks = 0u, cross_collisions = 0u;
    if (!verify_cross_profiles(argv[1], &cross_count, &cross_state_checks, &cross_collisions)) {
        (void)fclose(repro); free(related_entries); return EXIT_FAILURE;
    }
    (void)fclose(repro);
    free(related_entries);
    (void)printf("related_RELATED single_key_relations=%" PRIu64 " single_related_key_context_pairs=%" PRIu64
                 " structured_key_relations=%" PRIu64 " structured_context_pairs=%" PRIu64
                 " identical_excluded=%" PRIu64 " pair_context_state_checks=%" PRIu64
                 " output_collisions=%" PRIu64 " within_pair_repeated_differences=%" PRIu64 "\n",
                 single_pairs, single_pairs * CONTEXT_COUNT,
                 structured_pairs, structured_pairs * CONTEXT_COUNT,
                 identical_pairs, state_checks,
                 output_collisions, within_repeats);
    (void)printf("related_MIXED derivatives=%" PRIu64 " zero=%" PRIu64 " repeated=%" PRIu64 "\n",
                 mixed_count, mixed_zero, mixed_repeat);
    (void)printf("related_CROSS comparisons=%" PRIu64 " same_width_state_checks=%" PRIu64
                 " output_collisions=%" PRIu64 "\n", cross_count, cross_state_checks, cross_collisions);
    return EXIT_SUCCESS;
}

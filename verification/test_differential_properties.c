#include <inttypes.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define mutavex_derive differential_mutavex_derive
#include "../src/mutavex.c"
#undef mutavex_derive

#define differential_PAIRS UINT32_C(4096)
#define differential_CAMPAIGNS UINT32_C(32)
#define differential_SEED UINT64_C(0xE11D1FF3A710C0DE)

static uint64_t rng_state = differential_SEED;

static uint64_t rng_next(void)
{
    uint64_t x = rng_state;
    x ^= x >> 12;
    x ^= x << 25;
    x ^= x >> 27;
    rng_state = x;
    return x * UINT64_C(0x2545F4914F6CDD1D);
}

static uint32_t rng_u32(void)
{
    return (uint32_t)(rng_next() >> 32);
}

static uint32_t rol_test(uint32_t x, uint32_t r)
{
    r &= UINT32_C(31);
    return (uint32_t)((uint32_t)(x << r) | (uint32_t)(x >> ((UINT32_C(0) - r) & UINT32_C(31))));
}

static unsigned popcount32(uint32_t x)
{
    unsigned n = 0u;
    while (x != 0u) {
        x &= x - UINT32_C(1);
        ++n;
    }
    return n;
}

uint64_t add_xor_differential_count(uint32_t d, uint32_t delta_in,
                                    uint32_t delta_out)
{
    uint64_t count[2][2] = {{UINT64_C(1), UINT64_C(0)},
                            {UINT64_C(0), UINT64_C(0)}};
    for (unsigned i = 0u; i < 32u; ++i) {
        uint64_t next[2][2] = {{UINT64_C(0), UINT64_C(0)},
                              {UINT64_C(0), UINT64_C(0)}};
        const uint32_t di = (d >> i) & UINT32_C(1);
        const uint32_t ui = (delta_in >> i) & UINT32_C(1);
        const uint32_t vi = (delta_out >> i) & UINT32_C(1);
        for (unsigned c0 = 0u; c0 < 2u; ++c0) {
            for (unsigned c1 = 0u; c1 < 2u; ++c1) {
                for (uint32_t x = 0u; x < 2u; ++x) {
                    const uint32_t s0 = x + di + (uint32_t)c0;
                    const uint32_t s1 = (x ^ ui) + di + (uint32_t)c1;
                    if (((s0 ^ s1) & UINT32_C(1)) == vi) {
                        next[s0 >> 1][s1 >> 1] += count[c0][c1];
                    }
                }
            }
        }
        memcpy(count, next, sizeof count);
    }
    return count[0][0] + count[0][1] + count[1][0] + count[1][1];
}

static uint64_t add_xor_differential_count_width(uint32_t d, uint32_t delta_in,
                                                  uint32_t delta_out,
                                                  unsigned width)
{
    uint64_t count[2][2] = {{UINT64_C(1), UINT64_C(0)},
                            {UINT64_C(0), UINT64_C(0)}};
    for (unsigned i = 0u; i < width; ++i) {
        uint64_t next[2][2] = {{UINT64_C(0), UINT64_C(0)},
                              {UINT64_C(0), UINT64_C(0)}};
        const uint32_t di = (d >> i) & UINT32_C(1);
        const uint32_t ui = (delta_in >> i) & UINT32_C(1);
        const uint32_t vi = (delta_out >> i) & UINT32_C(1);
        for (unsigned c0 = 0u; c0 < 2u; ++c0) {
            for (unsigned c1 = 0u; c1 < 2u; ++c1) {
                for (uint32_t x = 0u; x < 2u; ++x) {
                    const uint32_t s0 = x + di + (uint32_t)c0;
                    const uint32_t s1 = (x ^ ui) + di + (uint32_t)c1;
                    if (((s0 ^ s1) & UINT32_C(1)) == vi) {
                        next[s0 >> 1][s1 >> 1] += count[c0][c1];
                    }
                }
            }
        }
        memcpy(count, next, sizeof count);
    }
    return count[0][0] + count[0][1] + count[1][0] + count[1][1];
}

static int fail(const char *test, uint64_t a, uint64_t b, uint64_t c,
                uint64_t expected, uint64_t actual)
{
    (void)fprintf(stderr,
                  "differential_FAIL test=%s a=0x%016" PRIx64 " b=0x%016" PRIx64
                  " c=0x%016" PRIx64 " expected=%" PRIu64 " actual=%" PRIu64
                  " seed=0x%016" PRIx64 "\n",
                  test, a, b, c, expected, actual, differential_SEED);
    return 0;
}

static int verify_width_exhaustive(unsigned width)
{
    const uint32_t limit = UINT32_C(1) << width;
    const uint32_t mask = limit - UINT32_C(1);
    uint64_t hist[4096];
    uint64_t bins = UINT64_C(0);
    for (uint32_t d = 0u; d < limit; ++d) {
        for (uint32_t dx = 0u; dx < limit; ++dx) {
            memset(hist, 0, (size_t)limit * sizeof hist[0]);
            for (uint32_t x = 0u; x < limit; ++x) {
                const uint32_t y0 = (x + d) & mask;
                const uint32_t y1 = ((x ^ dx) + d) & mask;
                ++hist[y0 ^ y1];
            }
            uint64_t total = UINT64_C(0);
            for (uint32_t dy = 0u; dy < limit; ++dy) {
                const uint64_t exact = add_xor_differential_count_width(d, dx, dy, width);
                if (hist[dy] != exact) {
                    return fail("width_histogram", width, d, dx, hist[dy], exact);
                }
                total += exact;
                ++bins;
            }
            if (total != (uint64_t)limit) {
                return fail("width_histogram_total", width, d, dx, limit, total);
            }
        }
    }
    (void)printf("differential_WIDTH_EXHAUSTIVE width=%u combinations=%" PRIu64
                 " histogram_bins=%" PRIu64 " status=PASS\n",
                 width, (uint64_t)limit * (uint64_t)limit, bins);
    return 1;
}

static int verify_width12(void)
{
    const uint32_t limit = UINT32_C(1) << 12;
    const uint32_t mask = limit - UINT32_C(1);
    uint64_t hist[4096];
    for (uint32_t case_index = 0u; case_index < 1024u; ++case_index) {
        const uint32_t d = rng_u32() & mask;
        const uint32_t dx = rng_u32() & mask;
        memset(hist, 0, sizeof hist);
        for (uint32_t x = 0u; x < limit; ++x) {
            const uint32_t y0 = (x + d) & mask;
            const uint32_t y1 = ((x ^ dx) + d) & mask;
            ++hist[y0 ^ y1];
        }
        uint64_t total = UINT64_C(0);
        for (uint32_t dy = 0u; dy < limit; ++dy) {
            const uint64_t exact = add_xor_differential_count_width(d, dx, dy, 12u);
            if (hist[dy] != exact) {
                return fail("width12_histogram", case_index, d, dx, hist[dy], exact);
            }
            total += exact;
        }
        if (total != UINT64_C(4096)) {
            return fail("width12_total", case_index, d, dx, UINT64_C(4096), total);
        }
    }
    (void)printf("differential_WIDTH_RANDOM width=12 cases=1024 histograms=1024 status=PASS\n");
    return 1;
}

static int verify_width32(void)
{
    static const uint32_t constants[] = {
        UINT32_C(0), UINT32_C(1), UINT32_C(2), UINT32_C(0x0000FFFF),
        UINT32_C(0x00010000), UINT32_C(0x7FFFFFFF), UINT32_C(0x80000000),
        UINT32_C(0x80000001), UINT32_C(0xAAAAAAAA), UINT32_C(0x55555555),
        UINT32_C(0xFFFFFFFE), UINT32_C(0xFFFFFFFF)
    };
    for (size_t i = 0u; i < sizeof constants / sizeof constants[0]; ++i) {
        const uint32_t d = constants[i];
        if (add_xor_differential_count(d, 0u, 0u) != (UINT64_C(1) << 32) ||
            add_xor_differential_count(d, 0u, 1u) != 0u ||
            add_xor_differential_count(d, UINT32_C(0x80000000),
                                       UINT32_C(0x80000000)) != (UINT64_C(1) << 32) ||
            add_xor_differential_count(d, UINT32_C(0x80000000), 0u) != 0u) {
            return fail("width32_boundaries", d, 0u, 0u, UINT64_C(1) << 32, 0u);
        }
    }
    for (uint32_t dx_index = 0u; dx_index < 256u; ++dx_index) {
        const uint32_t dx = rng_u32();
        if (add_xor_differential_count(0u, dx, dx) != (UINT64_C(1) << 32) ||
            add_xor_differential_count(0u, dx, dx ^ UINT32_C(1)) != 0u) {
            return fail("zero_addition", dx_index, dx, 0u, UINT64_C(1) << 32, 0u);
        }
    }
    (void)printf("differential_WIDTH32 checks=560 boundary_constants=12 zero_addition=256 status=PASS\n");
    return 1;
}

static void cell_configuration(uint32_t b, uint32_t c, unsigned *selector,
                               uint32_t *rotation, uint32_t *correction)
{
    const uint32_t u = (b ^ c) * UINT32_C(0x9E3779B1);
    const uint32_t v = u ^ (u >> 16);
    *rotation = v & UINT32_C(31);
    *selector = (unsigned)((v >> 5) & UINT32_C(1));
    const uint32_t q = (v >> 6) & UINT32_C(31);
    *correction = rol32((uint32_t)(v + c), q) ^ b;
}

static int verify_cell_configurations(FILE *counts_file)
{
    uint64_t configs[2] = {UINT64_C(0), UINT64_C(0)};
    uint64_t maximum_count = UINT64_C(0);
    uint32_t max_config = 0u, max_delta = 0u, max_output = 0u;
    for (uint32_t config = 0u; config < 4096u; ++config) {
        const uint32_t b = rng_u32();
        const uint32_t c = rng_u32();
        unsigned selector = 0u;
        uint32_t rotation = 0u, correction = 0u;
        cell_configuration(b, c, &selector, &rotation, &correction);
        ++configs[selector];
        for (unsigned bit = 0u; bit < 32u; ++bit) {
            const uint32_t dx = UINT32_C(1) << bit;
            uint64_t total = UINT64_C(0), best_count = UINT64_C(0);
            uint32_t possible = 0u, best_output = 0u;
            uint64_t deterministic_count = UINT64_C(0);
            char exact_counts[1024];
            size_t used = 0u;
            exact_counts[0] = '\0';
            if (selector != 0u) {
                best_output = rol_test(dx, rotation);
                best_count = UINT64_C(1) << 32;
                total = best_count;
                possible = 1u;
                deterministic_count = best_count;
                (void)snprintf(exact_counts, sizeof exact_counts, "%08" PRIx32 ":%" PRIu64,
                               best_output, best_count);
            } else {
                for (unsigned end = bit; end < 32u; ++end) {
                    const unsigned length = end - bit + 1u;
                    const uint64_t run = ((UINT64_C(1) << length) - UINT64_C(1)) << bit;
                    const uint32_t unrotated = (uint32_t)run;
                    const uint64_t count = add_xor_differential_count(
                        correction, dx, unrotated);
                    if (count == 0u) continue;
                    const uint32_t output = rol_test(unrotated, rotation);
                    const int wrote = snprintf(exact_counts + used,
                                               sizeof exact_counts - used,
                                               "%s%08" PRIx32 ":%" PRIu64,
                                               used == 0u ? "" : ";", output, count);
                    if (wrote < 0 || (size_t)wrote >= sizeof exact_counts - used) {
                        return fail("cell_count_buffer", config, bit, end, 0u, 1u);
                    }
                    used += (size_t)wrote;
                    total += count;
                    ++possible;
                    if (count > best_count) {
                        best_count = count;
                        best_output = output;
                    }
                }
            }
            if (total != (UINT64_C(1) << 32)) {
                return fail("cell_differential_total", config, bit, selector,
                            UINT64_C(1) << 32, total);
            }
            if (best_count > maximum_count) {
                maximum_count = best_count;
                max_config = config;
                max_delta = dx;
                max_output = best_output;
            }
            if (fprintf(counts_file,
                        "%" PRIu32 ",%u,%08" PRIx32 ",%08" PRIx32 ",%08" PRIx32
                        ",%u,%08" PRIx32 ",%u,%.12g,%" PRIu64 ",%" PRIu64 ",%08" PRIx32 ",%s\n",
                        config, selector, b, c, correction, rotation, dx, possible,
                        (double)best_count / 4294967296.0, deterministic_count,
                        best_count, best_output, exact_counts) < 0) {
                return fail("cell_csv_write", config, bit, 0u, 1u, 0u);
            }
        }
    }
    (void)printf("differential_CELL_CONFIGS cases=4096 selectors_add=%" PRIu64
                 " selectors_xor=%" PRIu64 " differentials=131072 max_count=%" PRIu64
                 " max_probability=%.12g config=%" PRIu32 " delta=0x%08" PRIx32
                 " output=0x%08" PRIx32 " status=PASS\n",
                 configs[0], configs[1], maximum_count,
                 (double)maximum_count / 4294967296.0,
                 max_config, max_delta, max_output);
    return 1;
}

static uint32_t stage_dimension(unsigned stage, unsigned depth, uint32_t domain)
{
    if (domain == UINT32_C(0x4F555450)) return stage < depth ? (uint32_t)stage : (uint32_t)(stage - depth);
    return stage < depth ? (uint32_t)stage : (uint32_t)(2u * depth - 1u - stage);
}

static int verify_pairs(FILE *pairs_file)
{
    uint64_t relation_count = 0u, cancelled = 0u, preserved = 0u;
    uint64_t expanded = 0u, contracted = 0u, changed = 0u;
    static const uint32_t domains[] = {
        UINT32_C(0x494E4954), UINT32_C(0x44415441),
        UINT32_C(0x46494E4C), UINT32_C(0x4F555450)
    };
    for (uint32_t case_index = 0u; case_index < 16384u; ++case_index) {
        const unsigned width_index = (unsigned)(rng_next() & UINT64_C(3));
        const unsigned n = 16u << width_index;
        const unsigned depth = 4u + width_index;
        const unsigned stage = (unsigned)(rng_next() % (uint64_t)(2u * depth));
        const uint32_t domain = domains[(unsigned)(rng_next() & UINT64_C(3))];
        const uint32_t dimension = stage_dimension(stage, depth, domain);
        const uint32_t mask = UINT32_C(1) << dimension;
        const uint32_t i = rng_u32() & ((uint32_t)n - 1u) & ~mask;
        const uint32_t j = i | mask;
        const uint32_t c = domain + UINT32_C(0x9E3779B9) *
            (UINT32_C(1) + (uint32_t)n * (uint32_t)stage + i);
        const uint32_t d = domain + UINT32_C(0x9E3779B9) *
            (UINT32_C(1) + (uint32_t)n * (uint32_t)stage + j);
        const uint32_t a = rng_u32(), b = rng_u32();
        const uint32_t a1 = cell(a, b, c);
        const uint32_t b1 = cell(b, a1, d);
        const uint32_t changes[4] = {UINT32_C(0x80000000), UINT32_C(0x80000000),
                                     UINT32_C(1) << (rng_u32() & UINT32_C(31)),
                                     UINT32_C(1) << (rng_u32() & UINT32_C(31))};
        for (unsigned variant = 0u; variant < 4u; ++variant) {
            const uint32_t av = a ^ (variant == 0u || variant == 2u ? changes[variant] : 0u);
            const uint32_t bv = b ^ (variant == 1u || variant == 3u ? changes[variant] : 0u);
            const uint32_t a1v = cell(av, bv, c);
            const uint32_t b1v = cell(bv, a1v, d);
            const uint32_t da1 = a1 ^ a1v;
            const uint32_t db1 = b1 ^ b1v;
            if (variant == 0u) {
                unsigned selector = 0u;
                uint32_t rotation = 0u, correction = 0u;
                cell_configuration(b, c, &selector, &rotation, &correction);
                (void)selector;
                (void)correction;
                if (da1 != rol_test(UINT32_C(0x80000000), rotation)) {
                    return fail("pair_msb_a_relation", case_index, a, b,
                                rol_test(UINT32_C(0x80000000), rotation), da1);
                }
                ++relation_count;
                if (db1 == 0u) ++cancelled;
                else if (db1 == da1) ++preserved;
                else if (popcount32(db1) > popcount32(da1)) ++expanded;
                else if (popcount32(db1) < popcount32(da1)) ++contracted;
                else ++changed;
            }
            if (fprintf(pairs_file,
                        "%" PRIu32 ",%u,%u,%u,%u,%u,%" PRIu32 ",%" PRIu32 ",%08" PRIx32
                        ",%08" PRIx32 ",%08" PRIx32 ",%08" PRIx32 ",%08" PRIx32
                        ",%08" PRIx32 ",%08" PRIx32 ",%u,%u\n",
                        case_index, n, domain, stage, variant,
                        (variant == 0u || variant == 2u) ? 0u : 1u,
                        i, j, c, d, a, b, changes[variant],
                        da1, db1, popcount32(da1), popcount32(db1)) < 0) {
                return fail("pair_csv_write", case_index, variant, 0u, 1u, 0u);
            }
        }
    }
    (void)printf("differential_PAIR_CASES baselines=16384 variants=65536 msb_relation_checks=%" PRIu64
                 " second_cell_cancel=%" PRIu64 " preserve=%" PRIu64
                 " expand=%" PRIu64 " contract=%" PRIu64 " equal_weight_changed=%" PRIu64 "\n",
                 relation_count, cancelled, preserved, expanded, contracted, changed);
    return 1;
}

static void make_context(uint8_t context[32], uint32_t selected_bit,
                         uint32_t sequence, uint64_t *state)
{
    for (unsigned i = 0u; i < 32u; ++i) context[i] = (uint8_t)(rng_next() >> 56);
    const unsigned selected_byte = selected_bit >> 3;
    const unsigned unique_start = selected_byte < 4u ? 4u : 0u;
    for (unsigned byte = 0u; byte < 4u; ++byte) {
        context[unique_start + byte] = (uint8_t)(sequence >> (byte * 8u));
    }
    context[selected_byte] &= (uint8_t)~(uint8_t)(UINT32_C(1) << (selected_bit & 7u));
    (void)state;
}

static int derive_once(const uint8_t key[16], const uint8_t context[32], uint8_t output[32])
{
    return differential_mutavex_derive(key, 16u, context, 32u, output, 32u) ? 1 : 0;
}

typedef struct {
    uint32_t key_index;
    uint32_t input_bit;
    uint32_t output_bit;
    uint32_t count;
    uint64_t seed;
} flag_record;

static int run_context_campaign(FILE *stats_file, FILE *repro_file,
                                uint64_t *total_calls, double epsilon,
                                double *max_bias, uint32_t *flag_count)
{
    uint8_t keys[4][16];
    for (unsigned key_index = 0u; key_index < 4u; ++key_index) {
        for (unsigned i = 0u; i < 16u; ++i) keys[key_index][i] = (uint8_t)(rng_next() >> 56);
    }
    flag_record *flags = (flag_record *)calloc((size_t)differential_CAMPAIGNS * 256u, sizeof *flags);
    if (flags == NULL) return fail("flag_allocation", 0u, 0u, 0u, 1u, 0u);
    uint32_t used_flags = 0u;
    uint64_t calls = 0u;
    double biggest_bias = 0.0;
    for (uint32_t campaign = 0u; campaign < differential_CAMPAIGNS; ++campaign) {
        const uint32_t key_index = campaign / 8u;
        const uint32_t input_bit = campaign % 8u == 0u ? 0u :
            (campaign % 8u == 1u ? 7u : (campaign % 8u == 2u ? 31u :
             (campaign % 8u == 3u ? 32u : (campaign % 8u == 4u ? 63u :
              (campaign % 8u == 5u ? 127u : (campaign % 8u == 6u ? 191u : 255u))))));
        uint64_t campaign_seed = differential_SEED ^
            ((uint64_t)key_index << 48) ^ ((uint64_t)input_bit << 32);
        rng_state = campaign_seed;
        uint32_t counts[256] = {0u};
        for (uint32_t pair = 0u; pair < differential_PAIRS; ++pair) {
            uint8_t context[32], modified[32], base_out[32], modified_out[32];
            make_context(context, input_bit, pair, &rng_state);
            memcpy(modified, context, sizeof modified);
            modified[input_bit >> 3] |= (uint8_t)(UINT32_C(1) << (input_bit & 7u));
            if (!derive_once(keys[key_index], context, base_out) ||
                !derive_once(keys[key_index], modified, modified_out)) {
                free(flags);
                return fail("context_derivation", campaign, pair, input_bit, 1u, 0u);
            }
            ++calls;
            ++calls;
            for (unsigned output_bit = 0u; output_bit < 256u; ++output_bit) {
                const unsigned byte = output_bit >> 3;
                const uint8_t bit_mask = (uint8_t)(UINT32_C(1) << (output_bit & 7u));
                if (((base_out[byte] ^ modified_out[byte]) & bit_mask) != 0u) {
                    ++counts[output_bit];
                }
            }
        }
        for (uint32_t output_bit = 0u; output_bit < 256u; ++output_bit) {
            const double probability = (double)counts[output_bit] / (double)differential_PAIRS;
            const double bias = fabs(probability - 0.5);
            if (bias > biggest_bias) biggest_bias = bias;
            const int flagged = bias > epsilon;
            if (flagged) {
                flags[used_flags++] = (flag_record){key_index, input_bit, output_bit,
                                                    counts[output_bit], campaign_seed};
            }
            if (fprintf(stats_file,
                        "%" PRIu32 ",%" PRIu32 ",%" PRIu32 ",%" PRIu32
                        ",%.12g,%.12g,%u,0x%016" PRIx64 "\n",
                        key_index, input_bit, output_bit, counts[output_bit],
                        probability, bias, (unsigned)flagged, campaign_seed) < 0) {
                free(flags);
                return fail("stats_csv_write", campaign, output_bit, 0u, 1u, 0u);
            }
        }
    }

    uint64_t reproduction_calls = UINT64_C(0);
    for (uint32_t index = 0u; index < used_flags; ++index) {
        const flag_record flag = flags[index];
        uint64_t seed = differential_SEED ^ UINT64_C(0x524550524F445543) ^
            ((uint64_t)flag.key_index << 48) ^ ((uint64_t)flag.input_bit << 32) ^ flag.output_bit;
        rng_state = seed;
        uint32_t count = 0u;
        for (uint32_t pair = 0u; pair < differential_PAIRS; ++pair) {
            uint8_t context[32], modified[32], base_out[32], modified_out[32];
            make_context(context, flag.input_bit, pair, &rng_state);
            memcpy(modified, context, sizeof modified);
            modified[flag.input_bit >> 3] |= (uint8_t)(UINT32_C(1) << (flag.input_bit & 7u));
            if (!derive_once(keys[flag.key_index], context, base_out) ||
                !derive_once(keys[flag.key_index], modified, modified_out)) {
                free(flags);
                return fail("reproduction_derivation", index, pair, flag.input_bit, 1u, 0u);
            }
            const unsigned out_byte = flag.output_bit >> 3;
            const uint8_t out_mask = (uint8_t)(UINT32_C(1) << (flag.output_bit & 7u));
            if (((base_out[out_byte] ^ modified_out[out_byte]) & out_mask) != 0u) ++count;
            ++reproduction_calls;
            ++reproduction_calls;
        }
        const double probability = (double)count / (double)differential_PAIRS;
        const int still_flagged = fabs(probability - 0.5) > epsilon;
        if (fprintf(repro_file,
                    "%" PRIu32 ",%" PRIu32 ",%" PRIu32 ",%" PRIu32
                    ",%.12g,%u,0x%016" PRIx64 "\n",
                    flag.key_index, flag.input_bit, flag.output_bit, count,
                    probability, (unsigned)still_flagged, seed) < 0) {
            free(flags);
            return fail("reproduction_csv_write", index, 0u, 0u, 1u, 0u);
        }
    }
    *total_calls = calls + reproduction_calls;
    *max_bias = biggest_bias;
    *flag_count = used_flags;
    (void)printf("differential_CONTEXT_CAMPAIGNS campaigns=32 pairs_each=4096 paired_derivations=131072"
                 " calls=%" PRIu64 " flags=%u epsilon=%.12g max_bias=%.12g reproduction_calls=%" PRIu64 "\n",
                 calls, used_flags, epsilon, biggest_bias, reproduction_calls);
    free(flags);
    return 1;
}

int main(int argc, char **argv)
{
    if (argc != 2) {
        (void)fprintf(stderr, "usage: test_differential evidence-directory\n");
        return EXIT_FAILURE;
    }
    char path[4096];
    const char *directory = argv[1];
    if (snprintf(path, sizeof path, "%s/differential-cell-counts.csv", directory) < 0) return EXIT_FAILURE;
    FILE *cell_file = fopen(path, "w");
    if (cell_file == NULL) { perror(path); return EXIT_FAILURE; }
    (void)fprintf(cell_file, "config,selector,b,c,correction,rotation,input_delta,possible_outputs,max_probability,deterministic_count,max_count,max_output,exact_output_counts\n");
    if (!verify_width_exhaustive(4u) || !verify_width_exhaustive(8u) ||
        !verify_width12() || !verify_width32() || !verify_cell_configurations(cell_file)) {
        (void)fclose(cell_file);
        return EXIT_FAILURE;
    }
    if (fclose(cell_file) != 0) return EXIT_FAILURE;

    if (snprintf(path, sizeof path, "%s/differential-paired-cell.csv", directory) < 0) return EXIT_FAILURE;
    FILE *pair_file = fopen(path, "w");
    if (pair_file == NULL) { perror(path); return EXIT_FAILURE; }
    (void)fprintf(pair_file, "baseline,state_words,domain,stage,variant,modified_word,i,j,c,d,a,b,input_difference,delta_a1,delta_b1,hamming_a1,hamming_b1\n");
    if (!verify_pairs(pair_file)) { (void)fclose(pair_file); return EXIT_FAILURE; }
    if (fclose(pair_file) != 0) return EXIT_FAILURE;

    char stats_path[4096], repro_path[4096];
    if (snprintf(stats_path, sizeof stats_path, "%s/differential-context-bit-counts.csv", directory) < 0 ||
        snprintf(repro_path, sizeof repro_path, "%s/differential-flag-reproduction.csv", directory) < 0) {
        return EXIT_FAILURE;
    }
    FILE *stats_file = fopen(stats_path, "w");
    FILE *repro_file = fopen(repro_path, "w");
    if (stats_file == NULL || repro_file == NULL) {
        perror("differential context evidence");
        if (stats_file != NULL) (void)fclose(stats_file);
        if (repro_file != NULL) (void)fclose(repro_file);
        return EXIT_FAILURE;
    }
    (void)fprintf(stats_file, "key_index,input_bit,output_bit,change_count,probability,abs_bias,flagged,seed\n");
    (void)fprintf(repro_file, "key_index,input_bit,output_bit,change_count,probability,still_flagged,seed\n");
    const double epsilon = sqrt(log((2.0 * (double)differential_CAMPAIGNS * 256.0) / 0.01) /
                                (2.0 * (double)differential_PAIRS));
    uint64_t derivation_calls = UINT64_C(0);
    double max_bias = 0.0;
    uint32_t flags = 0u;
    const int ok = run_context_campaign(stats_file, repro_file, &derivation_calls,
                                        epsilon, &max_bias, &flags);
    if (fclose(stats_file) != 0 || fclose(repro_file) != 0) return EXIT_FAILURE;
    if (!ok) return EXIT_FAILURE;
    (void)printf("differential_FINAL derivation_calls=%" PRIu64 " campaigns=32 pairs=131072"
                 " output_bit_observations=8192 max_abs_bias=%.12g epsilon=%.12g flags=%u\n",
                 derivation_calls, max_bias, epsilon, flags);
    return EXIT_SUCCESS;
}

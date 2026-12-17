#include <inttypes.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(_MSC_VER)
#define MUTAVEX_SSCANF sscanf_s
#else
#define MUTAVEX_SSCANF sscanf
#endif

#define mutavex_derive linear_mutavex_derive
#include "../src/mutavex.c"
#undef mutavex_derive

#define U32_MASK UINT32_C(0xFFFFFFFF)
#define linear_SEED UINT64_C(0xE12C0A771A710001)
#define CONTEXTS_PER_KEY UINT32_C(16384)

static uint64_t rng64_state = linear_SEED;

static uint64_t rng64(void)
{
    uint64_t x = rng64_state;
    x ^= x >> 12;
    x ^= x << 25;
    x ^= x >> 27;
    rng64_state = x;
    return x * UINT64_C(0x2545F4914F6CDD1D);
}

static uint32_t rng32(void)
{
    return (uint32_t)(rng64() >> 32);
}

static uint32_t xorshift32(uint32_t *state)
{
    uint32_t x = *state;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    *state = x;
    return x;
}

static uint32_t rol12(uint32_t x, uint32_t r)
{
    r &= UINT32_C(31);
    return (uint32_t)((uint32_t)(x << r) |
                      (uint32_t)(x >> ((UINT32_C(0) - r) & UINT32_C(31))));
}

static uint32_t ror12(uint32_t x, uint32_t r)
{
    return rol12(x, UINT32_C(0) - r);
}

static unsigned parity32(uint32_t x)
{
    x ^= x >> 16;
    x ^= x >> 8;
    x ^= x >> 4;
    x &= UINT32_C(0xF);
    return (unsigned)((UINT32_C(0x6996) >> x) & UINT32_C(1));
}

static unsigned parity_bytes_mask(const uint8_t *bytes, const uint8_t mask[32])
{
    unsigned parity = 0u;
    for (unsigned i = 0u; i < 32u; ++i)
        parity ^= parity32((uint32_t)(bytes[i] & mask[i]));
    return parity;
}

static uint64_t abs_i64(int64_t x)
{
    return x < 0 ? (uint64_t)(-(x + INT64_C(1))) + UINT64_C(1) : (uint64_t)x;
}

int64_t add_linear_walsh(uint32_t d, uint32_t alpha, uint32_t beta)
{
    int64_t count[2] = {INT64_C(1), INT64_C(0)};
    for (unsigned i = 0u; i < 32u; ++i) {
        int64_t next[2] = {INT64_C(0), INT64_C(0)};
        const uint32_t di = (d >> i) & UINT32_C(1);
        const uint32_t ai = (alpha >> i) & UINT32_C(1);
        const uint32_t bi = (beta >> i) & UINT32_C(1);
        for (uint32_t carry = 0u; carry < 2u; ++carry) {
            for (uint32_t x = 0u; x < 2u; ++x) {
                const uint32_t sum = x + di + carry;
                const uint32_t y = sum & UINT32_C(1);
                const uint32_t carry_next = sum >> 1;
                const uint32_t p = (ai & x) ^ (bi & y);
                if (p == 0u) next[carry_next] += count[carry];
                else next[carry_next] -= count[carry];
            }
        }
        count[0] = next[0];
        count[1] = next[1];
    }
    return count[0] + count[1];
}

static int64_t linear_walsh_width(uint32_t d, uint32_t alpha, uint32_t beta,
                                  unsigned width)
{
    int64_t count[2] = {INT64_C(1), INT64_C(0)};
    for (unsigned i = 0u; i < width; ++i) {
        int64_t next[2] = {INT64_C(0), INT64_C(0)};
        const uint32_t di = (d >> i) & UINT32_C(1);
        const uint32_t ai = (alpha >> i) & UINT32_C(1);
        const uint32_t bi = (beta >> i) & UINT32_C(1);
        for (uint32_t carry = 0u; carry < 2u; ++carry) {
            for (uint32_t x = 0u; x < 2u; ++x) {
                const uint32_t sum = x + di + carry;
                const uint32_t y = sum & UINT32_C(1);
                const uint32_t carry_next = sum >> 1;
                const uint32_t p = (ai & x) ^ (bi & y);
                if (p == 0u) next[carry_next] += count[carry];
                else next[carry_next] -= count[carry];
            }
        }
        count[0] = next[0];
        count[1] = next[1];
    }
    return count[0] + count[1];
}

static int fail(const char *test, uint64_t a, uint64_t b, uint64_t c,
                int64_t expected, int64_t actual)
{
    (void)fprintf(stderr,
                  "linear_FAIL test=%s a=0x%016" PRIx64 " b=0x%016" PRIx64
                  " c=0x%016" PRIx64 " expected=%" PRId64 " actual=%" PRId64
                  " seed=0x%016" PRIx64 "\n",
                  test, a, b, c, expected, actual, linear_SEED);
    return 0;
}

static int exhaustive_width(unsigned width, unsigned constants,
                            unsigned masks_per_constant, int exhaustive_masks)
{
    const uint32_t limit = UINT32_C(1) << width;
    const uint32_t mask = limit - UINT32_C(1);
    uint64_t checked = 0u;
    for (uint32_t di = 0u; di < constants; ++di) {
        const uint32_t d = exhaustive_masks ? di : (di * UINT32_C(37) + UINT32_C(0xA7)) & mask;
        for (uint32_t mi = 0u; mi < masks_per_constant; ++mi) {
            const uint32_t alpha = exhaustive_masks ? mi / limit :
                (mi * UINT32_C(73) + di * UINT32_C(19) + UINT32_C(0x35)) & mask;
            const uint32_t beta = exhaustive_masks ? mi & mask :
                (mi * UINT32_C(151) + di * UINT32_C(47) + UINT32_C(0xC3)) & mask;
            int64_t expected = 0;
            for (uint32_t x = 0u; x < limit; ++x) {
                const uint32_t y = (x + d) & mask;
                const unsigned p = parity32(alpha & x) ^ parity32(beta & y);
                expected += p == 0u ? INT64_C(1) : -INT64_C(1);
            }
            const int64_t exact = linear_walsh_width(d, alpha, beta, width);
            if (expected != exact) return fail("width_walsh", width, d, alpha, expected, exact);
            ++checked;
        }
    }
    (void)printf("linear_WIDTH width=%u coefficients=%" PRIu64 " exhaustive_inputs=%" PRIu64 " PASS\n",
                 width, checked, checked * (uint64_t)limit);
    return 1;
}

static int verify_exact_walsh(void)
{
    if (!exhaustive_width(4u, 16u, 256u, 1)) return 0;
    if (!exhaustive_width(8u, 64u, 256u, 0)) return 0;
    uint64_t cases = 0u;
    for (uint32_t i = 0u; i < 1024u; ++i) {
        const uint32_t d = rng32() & UINT32_C(0xFFF);
        const uint32_t alpha = rng32() & UINT32_C(0xFFF);
        const uint32_t beta = rng32() & UINT32_C(0xFFF);
        int64_t expected = 0;
        for (uint32_t x = 0u; x < 4096u; ++x) {
            const uint32_t y = (x + d) & UINT32_C(0xFFF);
            const unsigned p = parity32(alpha & x) ^ parity32(beta & y);
            expected += p == 0u ? INT64_C(1) : -INT64_C(1);
        }
        const int64_t exact = linear_walsh_width(d, alpha, beta, 12u);
        if (expected != exact) return fail("width12_walsh", i, d, alpha, expected, exact);
        ++cases;
    }
    static const uint32_t boundary[] = {
        UINT32_C(0), UINT32_C(1), UINT32_C(2), UINT32_C(0x0000FFFF),
        UINT32_C(0x00010000), UINT32_C(0x7FFFFFFF), UINT32_C(0x80000000),
        UINT32_C(0x80000001), UINT32_C(0xAAAAAAAA), UINT32_C(0x55555555),
        UINT32_C(0xFFFFFFFE), UINT32_C(0xFFFFFFFF)
    };
    for (size_t i = 0u; i < sizeof boundary / sizeof boundary[0]; ++i) {
        const uint32_t d = boundary[i];
        if (add_linear_walsh(d, 0u, 0u) != INT64_C(4294967296))
            return fail("identity_00", d, 0u, 0u, INT64_C(4294967296), add_linear_walsh(d, 0u, 0u));
        for (size_t j = 0u; j < sizeof boundary / sizeof boundary[0]; ++j) {
            const uint32_t alpha = boundary[j];
            const uint32_t beta = boundary[(j + i) % (sizeof boundary / sizeof boundary[0])];
            const int64_t got_a = add_linear_walsh(d, alpha, 0u);
            const int64_t got_b = add_linear_walsh(d, 0u, beta);
            if (alpha != 0u && got_a != 0)
                return fail("identity_alpha", d, alpha, 0u, 0, got_a);
            if (beta != 0u && got_b != 0)
                return fail("identity_beta", d, 0u, beta, 0, got_b);
            const int64_t zero_d = add_linear_walsh(0u, alpha, beta);
            const int64_t zero_expected = alpha == beta ? INT64_C(4294967296) : 0;
            if (zero_d != zero_expected)
                return fail("zero_constant", alpha, beta, 0u, zero_expected, zero_d);
        }
    }
    (void)printf("linear_EXACT width12_cases=%" PRIu64 " width32_boundary_identities=%u PASS\n",
                 cases, 12u * 12u);
    return 1;
}

typedef struct {
    uint32_t config;
    uint32_t selector;
    uint32_t b;
    uint32_t c;
    uint32_t correction;
    uint32_t rotation;
} cell_config;

static int read_cell_configs(const char *path, cell_config configs[4096])
{
    FILE *file = fopen(path, "r");
    if (file == NULL) { perror(path); return 0; }
    char line[2048];
    if (fgets(line, sizeof line, file) == NULL) { (void)fclose(file); return 0; }
    uint32_t loaded = 0u;
    while (fgets(line, sizeof line, file) != NULL) {
        unsigned config = 0u, selector = 0u, rotation = 0u;
        unsigned b = 0u, c = 0u, correction = 0u;
        if (MUTAVEX_SSCANF(line, "%u,%u,%x,%x,%x,%u", &config, &selector, &b, &c,
                   &correction, &rotation) != 6) {
            (void)fclose(file);
            return fail("config_parse", loaded, 0u, 0u, 6, 0);
        }
        if (config >= 4096u) { (void)fclose(file); return 0; }
        if (loaded == config) {
            configs[config] = (cell_config){config, selector, b, c, correction, rotation};
            ++loaded;
        } else if (config > loaded) {
            (void)fclose(file);
            return fail("config_sequence", loaded, config, 0u, loaded, config);
        }
    }
    (void)fclose(file);
    return loaded == 4096u ? 1 : fail("config_count", loaded, 0u, 0u, 4096, loaded);
}

typedef struct { uint64_t absolute; } walsh_value;

static int compare_walsh(const void *left, const void *right)
{
    const walsh_value *a = (const walsh_value *)left;
    const walsh_value *b = (const walsh_value *)right;
    return a->absolute < b->absolute ? -1 : (a->absolute > b->absolute ? 1 : 0);
}

static int verify_cell_correlations(const char *evidence_dir)
{
    char config_path[4096], histogram_path[4096], maximum_path[4096];
    (void)snprintf(config_path, sizeof config_path, "%s/controller-configurations.csv", evidence_dir);
    (void)snprintf(histogram_path, sizeof histogram_path, "%s/linear-cell-walsh-hist.csv", evidence_dir);
    (void)snprintf(maximum_path, sizeof maximum_path, "%s/linear-cell-walsh-max.csv", evidence_dir);
    cell_config configs[4096];
    if (!read_cell_configs(config_path, configs)) return 0;
    const size_t total = (size_t)4096u * 32u * 32u;
    walsh_value *values[2] = {
        (walsh_value *)malloc(total * sizeof(walsh_value)),
        (walsh_value *)malloc(total * sizeof(walsh_value))
    };
    if (values[0] == NULL || values[1] == NULL) {
        free(values[0]); free(values[1]);
        return fail("walsh_alloc", total, 0u, 0u, 1, 0);
    }
    size_t used[2] = {0u, 0u};
    uint64_t zero[2] = {0u, 0u}, unit[2] = {0u, 0u}, max_abs[2] = {0u, 0u};
    uint32_t max_config[2] = {0u, 0u}, max_alpha[2] = {0u, 0u}, max_beta[2] = {0u, 0u};
    uint64_t max_b[2] = {0u, 0u}, max_c[2] = {0u, 0u};
    uint32_t max_rotation[2] = {0u, 0u};
    const uint64_t full = UINT64_C(1) << 32;
    for (uint32_t ci = 0u; ci < 4096u; ++ci) {
        const cell_config cfg = configs[ci];
        for (unsigned ai = 0u; ai < 32u; ++ai) {
            const uint32_t alpha = UINT32_C(1) << ai;
            for (unsigned bi = 0u; bi < 32u; ++bi) {
                const uint32_t beta = UINT32_C(1) << bi;
                const uint32_t beta_rot = ror12(beta, cfg.rotation);
                int64_t walsh = 0;
                if (cfg.selector == 0u) {
                    walsh = add_linear_walsh(cfg.correction, alpha, beta_rot);
                } else if (alpha == beta_rot) {
                    walsh = parity32(beta_rot & cfg.correction) == 0u ? INT64_C(4294967296) : -INT64_C(4294967296);
                }
                const uint64_t absolute = abs_i64(walsh);
                const unsigned selector = cfg.selector;
                values[selector][used[selector]++].absolute = absolute;
                if (absolute == 0u) ++zero[selector];
                if (absolute == full) ++unit[selector];
                if (absolute > max_abs[selector]) {
                    max_abs[selector] = absolute;
                    max_config[selector] = ci;
                    max_alpha[selector] = alpha;
                    max_beta[selector] = beta;
                    max_b[selector] = cfg.b;
                    max_c[selector] = cfg.c;
                    max_rotation[selector] = cfg.rotation;
                }
            }
        }
    }
    FILE *hist = fopen(histogram_path, "w"), *maximum = fopen(maximum_path, "w");
    if (hist == NULL || maximum == NULL) {
        perror("linear cell evidence");
        if (hist != NULL) (void)fclose(hist);
        if (maximum != NULL) (void)fclose(maximum);
        free(values[0]); free(values[1]);
        return 0;
    }
    (void)fprintf(hist, "selector,absolute_walsh,count\n");
    (void)fprintf(maximum, "selector,maximum_absolute_walsh,maximum_absolute_correlation,zero_count,unit_correlation_count,config,b,c,rotation,alpha,beta\n");
    for (unsigned selector = 0u; selector < 2u; ++selector) {
        qsort(values[selector], used[selector], sizeof(values[selector][0]), compare_walsh);
        size_t index = 0u;
        while (index < used[selector]) {
            const uint64_t value = values[selector][index].absolute;
            size_t end = index + 1u;
            while (end < used[selector] && values[selector][end].absolute == value) ++end;
            (void)fprintf(hist, "%u,%" PRIu64 ",%zu\n", selector, value, end - index);
            index = end;
        }
        (void)fprintf(maximum, "%u,%" PRIu64 ",%.12g,%" PRIu64 ",%" PRIu64
                      ",%" PRIu32 ",%08" PRIx64 ",%08" PRIx64 ",%u,%08" PRIx32 ",%08" PRIx32 "\n",
                      selector, max_abs[selector], (double)max_abs[selector] / (double)full,
                      zero[selector], unit[selector], max_config[selector], max_b[selector],
                      max_c[selector], max_rotation[selector], max_alpha[selector], max_beta[selector]);
        (void)printf("linear_CELL selector=%s coefficients=%zu max_abs=%" PRIu64
                     " max_corr=%.12g zeros=%" PRIu64 " unit=%" PRIu64
                     " max_config=%" PRIu32 " alpha=0x%08" PRIx32 " beta=0x%08" PRIx32 "\n",
                     selector == 0u ? "ADD" : "XOR", used[selector], max_abs[selector],
                     (double)max_abs[selector] / (double)full, zero[selector], unit[selector],
                     max_config[selector], max_alpha[selector], max_beta[selector]);
    }
    const int close_ok = fclose(hist) == 0 && fclose(maximum) == 0;
    free(values[0]); free(values[1]);
    return close_ok;
}

static void cell_params(uint32_t b, uint32_t c, unsigned *selector,
                        uint32_t *rotation, uint32_t *correction)
{
    const uint32_t u = (b ^ c) * UINT32_C(0x9E3779B1);
    const uint32_t v = u ^ (u >> 16);
    *selector = (unsigned)((v >> 5) & UINT32_C(1));
    *rotation = v & UINT32_C(31);
    const uint32_t q = (v >> 6) & UINT32_C(31);
    *correction = rol32((uint32_t)(v + c), q) ^ b;
}

static uint32_t stage_dimension12(unsigned stage, unsigned depth, uint32_t domain)
{
    if (domain == UINT32_C(0x4F555450)) return stage < depth ? (uint32_t)stage : (uint32_t)(stage - depth);
    return stage < depth ? (uint32_t)stage : (uint32_t)(2u * depth - 1u - stage);
}

static int verify_pair_correlations(FILE *file)
{
    static const uint32_t domains[4] = {UINT32_C(0x494E4954), UINT32_C(0x44415441),
                                        UINT32_C(0x46494E4C), UINT32_C(0x4F555450)};
    uint64_t exact_xor_checks = 0u;
    uint64_t pair_evaluations = 0u;
    (void)fprintf(file, "controller,state_words,domain,stage,i,j,B,c,d,selector,rotation,alpha,beta_a,beta_b,signed_sum,sample_count,empirical_correlation,exact_first_correlation,relation\n");
    for (uint32_t controller = 0u; controller < 256u; ++controller) {
        const unsigned width_index = controller & 3u;
        const unsigned n = 16u << width_index;
        const unsigned depth = 4u + width_index;
        const uint32_t domain = domains[(controller >> 2) & 3u];
        const unsigned stage = (controller * 7u + 3u) % (2u * depth);
        const uint32_t dimension = stage_dimension12(stage, depth, domain);
        const uint32_t mask = UINT32_C(1) << dimension;
        const uint32_t i = ((controller * UINT32_C(0x9E3779B9)) & ((uint32_t)n - 1u)) & ~mask;
        const uint32_t j = i | mask;
        const uint32_t c = domain + UINT32_C(0x9E3779B9) *
            (UINT32_C(1) + (uint32_t)n * (uint32_t)stage + i);
        const uint32_t d = domain + UINT32_C(0x9E3779B9) *
            (UINT32_C(1) + (uint32_t)n * (uint32_t)stage + j);
        const uint32_t b = rng32();
        unsigned selector = 0u;
        uint32_t rotation = 0u, correction = 0u;
        cell_params(b, c, &selector, &rotation, &correction);
        uint32_t as[4096], a1s[4096], b1s[4096];
        uint32_t xstate = UINT32_C(0xA341316C) ^ (controller * UINT32_C(0x9E3779B9));
        if (xstate == 0u) xstate = UINT32_C(1);
        for (uint32_t sample = 0u; sample < 4096u; ++sample) {
            const uint32_t a = xorshift32(&xstate);
            as[sample] = a;
            a1s[sample] = cell(a, b, c);
            b1s[sample] = cell(b, a1s[sample], d);
            ++pair_evaluations;
        }
        for (unsigned abit = 0u; abit < 32u; ++abit) {
            const uint32_t alpha = UINT32_C(1) << abit;
            const uint32_t beta_a = rol12(alpha, rotation);
            int64_t sum = 0;
            int expected_sign = 0;
            if (selector != 0u) {
                expected_sign = parity32(alpha & correction) == 0u ? 1 : -1;
            }
            for (uint32_t sample = 0u; sample < 4096u; ++sample) {
                const unsigned bit = parity32(alpha & as[sample]) ^ parity32(beta_a & a1s[sample]);
                sum += bit == 0u ? INT64_C(1) : -INT64_C(1);
                if (selector != 0u && (bit == 0u ? 1 : -1) != expected_sign) {
                    return fail("xor_pair_relation", controller, abit, sample, expected_sign,
                                bit == 0u ? 1 : -1);
                }
            }
            if (selector != 0u) ++exact_xor_checks;
            const int64_t expected = selector == 0u ? add_linear_walsh(correction, alpha, alpha) :
                (int64_t)expected_sign * INT64_C(4294967296);
            (void)fprintf(file,
                          "%u,%u,%08" PRIx32 ",%u,%" PRIu32 ",%" PRIu32 ",%08" PRIx32
                          ",%08" PRIx32 ",%08" PRIx32 ",%u,%u,%08" PRIx32 ",%08" PRIx32
                          ",%08" PRIx32 ",%" PRId64 ",4096,%.12g,%.12g,first\n",
                          controller, n, domain, stage, i, j, b, c, d, selector, rotation,
                          alpha, beta_a, 0u, sum, (double)sum / 4096.0,
                          (double)expected / 4294967296.0);

            for (unsigned bbit = 0u; bbit < 32u; ++bbit) {
                const uint32_t beta_b = UINT32_C(1) << bbit;
                int64_t second_sum = 0;
                for (uint32_t sample = 0u; sample < 4096u; ++sample) {
                    const unsigned bit = parity32(alpha & as[sample]) ^ parity32(beta_b & b1s[sample]);
                    second_sum += bit == 0u ? INT64_C(1) : -INT64_C(1);
                }
                (void)fprintf(file,
                              "%u,%u,%08" PRIx32 ",%u,%" PRIu32 ",%" PRIu32 ",%08" PRIx32
                              ",%08" PRIx32 ",%08" PRIx32 ",%u,%u,%08" PRIx32 ",00000000"
                              ",%08" PRIx32 ",%" PRId64 ",4096,%.12g,,second\n",
                              controller, n, domain, stage, i, j, b, c, d, selector, rotation,
                              alpha, beta_b, second_sum, (double)second_sum / 4096.0);
            }
        }
    }
    (void)printf("linear_PAIR_LINEAR campaigns=256 samples_each=4096 pair_evaluations=%" PRIu64
                 " first_relations=%u xor_exact_checks=%" PRIu64 " correlations=%u\n",
                 pair_evaluations, 256u * 32u, exact_xor_checks, 256u * 32u * 33u);
    return 1;
}

static void mask_for_context(unsigned mask_index, uint8_t mask[32])
{
    memset(mask, 0, 32u);
    static const unsigned bits[8] = {0u, 7u, 31u, 32u, 63u, 127u, 191u, 255u};
    if (mask_index == 0u) return;
    if (mask_index <= 8u) {
        const unsigned bit = bits[mask_index - 1u];
        mask[bit >> 3] |= (uint8_t)(UINT32_C(1) << (bit & 7u));
        return;
    }
    const unsigned pair = mask_index - 9u;
    const unsigned a = bits[pair], b = bits[pair + 1u];
    mask[a >> 3] |= (uint8_t)(UINT32_C(1) << (a & 7u));
    mask[b >> 3] |= (uint8_t)(UINT32_C(1) << (b & 7u));
}

static void mask_for_output(unsigned mask_index, uint8_t mask[32])
{
    memset(mask, 0, 32u);
    const unsigned byte = mask_index & 31u;
    mask[byte] = UINT8_C(1);
    if (mask_index >= 32u) mask[byte] |= UINT8_C(2);
}

static uint64_t fnv_context(const uint8_t context[32])
{
    uint64_t hash = UINT64_C(14695981039346656037);
    for (unsigned i = 0u; i < 32u; ++i) {
        hash ^= context[i];
        hash *= UINT64_C(1099511628211);
    }
    return hash;
}

static int new_unique_context(uint8_t context[32], uint32_t sequence,
                              uint32_t *xstate, uint8_t contexts[16384][32],
                              uint32_t slots[32768], uint32_t used)
{
    for (;;) {
        for (unsigned i = 0u; i < 32u; ++i) context[i] = (uint8_t)(xorshift32(xstate) >> 24);
        uint64_t hash = fnv_context(context);
        size_t slot = (size_t)(hash & UINT64_C(32767));
        while (slots[slot] != 0u) {
            const uint32_t other = slots[slot] - 1u;
            if (memcmp(context, contexts[other], 32u) == 0) break;
            slot = (slot + 1u) & (size_t)32767u;
        }
        if (slots[slot] != 0u) continue;
        if (used >= CONTEXTS_PER_KEY) return 0;
        slots[slot] = sequence + 1u;
        return 1;
    }
}

static int collect_derivation_campaign(const uint8_t key[16], uint32_t seed,
                                       uint32_t matches[16][64])
{
    uint8_t contexts[16384][32];
    uint32_t slots[32768] = {0u};
    uint8_t input_masks[16][32], output_masks[64][32];
    for (unsigned i = 0u; i < 16u; ++i) mask_for_context(i, input_masks[i]);
    for (unsigned i = 0u; i < 64u; ++i) mask_for_output(i, output_masks[i]);
    memset(matches, 0, 16u * 64u * sizeof(uint32_t));
    uint32_t xstate = seed == 0u ? UINT32_C(1) : seed;
    for (uint32_t sample = 0u; sample < CONTEXTS_PER_KEY; ++sample) {
        uint8_t output[32];
        if (!new_unique_context(contexts[sample], sample, &xstate, contexts, slots, sample)) return 0;
        if (!linear_mutavex_derive(key, 16u, contexts[sample], 32u, output, sizeof output)) return 0;
        unsigned input_parity[16], output_parity[64];
        for (unsigned im = 0u; im < 16u; ++im)
            input_parity[im] = parity_bytes_mask(contexts[sample], input_masks[im]);
        for (unsigned om = 0u; om < 64u; ++om)
            output_parity[om] = parity_bytes_mask(output, output_masks[om]);
        for (unsigned im = 0u; im < 16u; ++im)
            for (unsigned om = 0u; om < 64u; ++om)
                if (input_parity[im] == output_parity[om]) ++matches[im][om];
    }
    return 1;
}

typedef struct { uint32_t key, input_mask, output_mask, equal_count; } flagged_observation;

static int verify_full_derivations(const char *evidence_dir)
{
    char stats_path[4096], repro_path[4096];
    (void)snprintf(stats_path, sizeof stats_path, "%s/linear-derivation-linear.csv", evidence_dir);
    (void)snprintf(repro_path, sizeof repro_path, "%s/linear-derivation-reproductions.csv", evidence_dir);
    FILE *stats = fopen(stats_path, "w"), *repro = fopen(repro_path, "w");
    if (stats == NULL || repro == NULL) {
        perror("linear derivation evidence");
        if (stats != NULL) (void)fclose(stats);
        if (repro != NULL) (void)fclose(repro);
        return 0;
    }
    (void)fprintf(stats, "key_index,input_mask_index,output_mask_index,equal_count,sample_count,probability,correlation,abs_bias,flagged,seed\n");
    (void)fprintf(repro, "key_index,input_mask_index,output_mask_index,original_equal_count,reproduction_equal_count,probability,correlation,abs_bias,still_flagged,seed\n");
    const unsigned observation_total = 4u * 16u * 64u;
    const double epsilon = sqrt(log((2.0 * (double)observation_total) / 0.01) /
                                (2.0 * (double)CONTEXTS_PER_KEY));
    flagged_observation flags[4096];
    unsigned flag_count = 0u;
    double max_bias = 0.0;
    uint64_t calls = 0u;
    uint8_t keys[4][16];
    for (unsigned key_index = 0u; key_index < 4u; ++key_index)
        for (unsigned byte = 0u; byte < 16u; ++byte) keys[key_index][byte] = (uint8_t)(rng64() >> 56);
    for (unsigned key_index = 0u; key_index < 4u; ++key_index) {
        uint32_t matches[16][64];
        const uint32_t seed = UINT32_C(0x12A00001) ^ (key_index * UINT32_C(0x9E3779B9));
        if (!collect_derivation_campaign(keys[key_index], seed, matches)) {
            (void)fclose(stats); (void)fclose(repro); return 0;
        }
        calls += CONTEXTS_PER_KEY;
        for (unsigned im = 0u; im < 16u; ++im) {
            for (unsigned om = 0u; om < 64u; ++om) {
                const double probability = (double)matches[im][om] / (double)CONTEXTS_PER_KEY;
                const double bias = fabs(probability - 0.5);
                const int flagged = bias > epsilon;
                if (bias > max_bias) max_bias = bias;
                if (flagged) flags[flag_count++] = (flagged_observation){key_index, im, om, matches[im][om]};
                (void)fprintf(stats, "%u,%u,%u,%" PRIu32 ",%u,%.12g,%.12g,%.12g,%u,0x%08" PRIx32 "\n",
                              key_index, im, om, matches[im][om], CONTEXTS_PER_KEY,
                              probability, 2.0 * probability - 1.0, bias, (unsigned)flagged, seed);
            }
        }
    }
    unsigned reproduced = 0u, still_flagged = 0u;
    for (unsigned key_index = 0u; key_index < 4u; ++key_index) {
        int has_flags = 0;
        for (unsigned i = 0u; i < flag_count; ++i) if (flags[i].key == key_index) has_flags = 1;
        if (!has_flags) continue;
        uint32_t matches[16][64];
        const uint32_t seed = UINT32_C(0x12B00001) ^ (key_index * UINT32_C(0x85EBCA6B));
        if (!collect_derivation_campaign(keys[key_index], seed, matches)) {
            (void)fclose(stats); (void)fclose(repro); return 0;
        }
        calls += CONTEXTS_PER_KEY;
        for (unsigned i = 0u; i < flag_count; ++i) {
            if (flags[i].key != key_index) continue;
            const uint32_t count = matches[flags[i].input_mask][flags[i].output_mask];
            const double probability = (double)count / (double)CONTEXTS_PER_KEY;
            const double bias = fabs(probability - 0.5);
            const int still = bias > epsilon;
            ++reproduced;
            if (still) ++still_flagged;
            (void)fprintf(repro, "%u,%u,%u,%" PRIu32 ",%" PRIu32 ",%.12g,%.12g,%.12g,%u,0x%08" PRIx32 "\n",
                          key_index, flags[i].input_mask, flags[i].output_mask,
                          flags[i].equal_count, count, probability, 2.0 * probability - 1.0,
                          bias, (unsigned)still, seed);
        }
    }
    const int ok = fclose(stats) == 0 && fclose(repro) == 0;
    (void)printf("linear_DERIVATION keys=4 contexts_per_key=16384 calls=%" PRIu64
                 " observations=4096 max_bias=%.12g epsilon=%.12g flags=%u reproduced=%u still_flagged=%u\n",
                 calls, max_bias, epsilon, flag_count, reproduced, still_flagged);
    return ok;
}

int main(int argc, char **argv)
{
    if (argc != 2) {
        (void)fprintf(stderr, "usage: test_linear evidence-directory\n");
        return EXIT_FAILURE;
    }
    if (!verify_exact_walsh()) return EXIT_FAILURE;
    if (!verify_cell_correlations(argv[1])) return EXIT_FAILURE;
    char pair_path[4096];
    (void)snprintf(pair_path, sizeof pair_path, "%s/linear-paired-linear.csv", argv[1]);
    FILE *pair_file = fopen(pair_path, "w");
    if (pair_file == NULL) { perror(pair_path); return EXIT_FAILURE; }
    const int pair_ok = verify_pair_correlations(pair_file);
    if (fclose(pair_file) != 0 || !pair_ok) return EXIT_FAILURE;
    if (!verify_full_derivations(argv[1])) return EXIT_FAILURE;
    return EXIT_SUCCESS;
}

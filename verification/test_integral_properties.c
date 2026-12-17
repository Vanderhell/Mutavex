#include <inttypes.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(_MSC_VER)
#define MUTAVEX_SSCANF sscanf_s
#else
#define MUTAVEX_SSCANF sscanf
#endif

void integral_reference_bind(const uint8_t key[16], const uint8_t context[32],
                           uint32_t state[16]);
void integral_reference_output_block(const uint32_t state[16], uint64_t index,
                                   uint8_t output[32]);

#define mutavex_derive integral_optimized_derive
#include "../src/mutavex.c"
#undef mutavex_derive

#define integral_SEED UINT64_C(0xE13C0BEA20261213)
#define MAX_CUBE_ORDER 16u
#define CONTEXT_BASELINES 4u

static uint64_t random_state = integral_SEED;

static uint64_t random64(void)
{
    uint64_t x = random_state;
    x ^= x >> 12;
    x ^= x << 25;
    x ^= x >> 27;
    random_state = x;
    return x * UINT64_C(0x2545F4914F6CDD1D);
}

static uint32_t random32(void)
{
    return (uint32_t)(random64() >> 32);
}

static unsigned popcount32(uint32_t x)
{
    unsigned n = 0u;
    while (x != 0u) { x &= x - UINT32_C(1); ++n; }
    return n;
}

static unsigned popcount_unsigned(unsigned x)
{
    unsigned n = 0u;
    while (x != 0u) { x &= x - 1u; ++n; }
    return n;
}

static int fail(const char *test, uint64_t a, uint64_t b, uint64_t c,
                uint64_t expected, uint64_t actual)
{
    (void)fprintf(stderr,
                  "integral_FAIL test=%s a=0x%016" PRIx64 " b=0x%016" PRIx64
                  " c=0x%016" PRIx64 " expected=%" PRIu64 " actual=%" PRIu64
                  " seed=0x%016" PRIx64 "\n",
                  test, a, b, c, expected, actual, integral_SEED);
    return 0;
}

typedef uint32_t (*word_function)(uint32_t input, const void *context);

static uint32_t function_identity(uint32_t x, const void *context)
{
    (void)context; return x;
}

static uint32_t function_constant(uint32_t x, const void *context)
{
    (void)x; return *(const uint32_t *)context;
}

static uint32_t function_xor(uint32_t x, const void *context)
{
    return x ^ *(const uint32_t *)context;
}

static uint32_t function_rotate(uint32_t x, const void *context)
{
    const uint32_t r = *(const uint32_t *)context & UINT32_C(31);
    return (uint32_t)((x << r) | (x >> ((UINT32_C(0) - r) & UINT32_C(31))));
}

static uint32_t function_add_width(uint32_t x, const void *context)
{
    const uint32_t packed = *(const uint32_t *)context;
    const unsigned width = (unsigned)(packed >> 24);
    const uint32_t mask = (UINT32_C(1) << width) - UINT32_C(1);
    return (x + (packed & UINT32_C(0x00FFFFFF))) & mask;
}

typedef struct { uint32_t b, c; } cell_context;

static uint32_t function_cell(uint32_t x, const void *context)
{
    const cell_context *cfg = (const cell_context *)context;
    return cell(x, cfg->b, cfg->c);
}

static uint32_t cube_eval_u32(uint32_t input, const unsigned *positions,
                              unsigned order, word_function function,
                              const void *context)
{
    uint32_t cleared = input;
    for (unsigned j = 0u; j < order; ++j)
        cleared &= ~(UINT32_C(1) << positions[j]);
    uint32_t derivative = 0u;
    const uint32_t members = UINT32_C(1) << order;
    for (uint32_t t = 0u; t < members; ++t) {
        uint32_t x = cleared;
        for (unsigned j = 0u; j < order; ++j)
            if ((t & (UINT32_C(1) << j)) != 0u)
                x |= UINT32_C(1) << positions[j];
        derivative ^= function(x, context);
    }
    return derivative;
}

static unsigned choose_positions(unsigned width, unsigned order,
                                 unsigned combination, unsigned positions[16])
{
    unsigned found = 0u;
    for (unsigned bit = 0u; bit < width; ++bit) {
        if ((combination & (1u << bit)) != 0u) positions[found++] = bit;
    }
    return found == order;
}

static int verify_controls(void)
{
    static const unsigned orders[] = {2u, 4u, 8u, 12u, 16u};
    const uint32_t xor_constant = UINT32_C(0xA5C39E71);
    const uint32_t rotation = UINT32_C(13);
    const uint32_t constant = UINT32_C(0x6B1D7F93);
    uint64_t tested = 0u;
    for (size_t oi = 0u; oi < sizeof orders / sizeof orders[0]; ++oi) {
        const unsigned order = orders[oi];
        unsigned positions[MAX_CUBE_ORDER];
        for (unsigned j = 0u; j < order; ++j) positions[j] = j;
        for (unsigned sample = 0u; sample < 16u; ++sample) {
            const uint32_t input = random32();
            const word_function functions[4] = {function_identity, function_constant,
                                                 function_xor, function_rotate};
            const void *contexts[4] = {NULL, &constant, &xor_constant, &rotation};
            for (unsigned f = 0u; f < 4u; ++f) {
                const uint32_t derivative = cube_eval_u32(input, positions, order,
                                                          functions[f], contexts[f]);
                if (derivative != 0u)
                    return fail("positive_control", order, sample, f, 0u, derivative);
                ++tested;
            }
        }
    }

    for (unsigned width = 4u; width <= 8u; width += 4u) {
        const unsigned max_order = width;
        const uint32_t limit = UINT32_C(1) << width;
        const uint32_t mask = limit - UINT32_C(1);
        for (uint32_t d = 0u; d < limit; ++d) {
            for (uint32_t base = 0u; base < limit; ++base) {
                for (unsigned order = 2u; order <= max_order; order *= 2u) {
                    const unsigned subset_limit = 1u << width;
                    for (unsigned subset = 0u; subset < subset_limit; ++subset) {
                        if (popcount_unsigned(subset) != order) continue;
                        unsigned positions[16];
                        (void)choose_positions(width, order, subset, positions);
                        const uint32_t packed = ((uint32_t)width << 24) | d;
                        const uint32_t got = cube_eval_u32(base, positions, order,
                                                          function_add_width, &packed);
                        uint32_t cleared = base & mask;
                        for (unsigned j = 0u; j < order; ++j)
                            cleared &= ~(UINT32_C(1) << positions[j]);
                        uint32_t independent = 0u;
                        const uint32_t members = UINT32_C(1) << order;
                        for (uint32_t t = 0u; t < members; ++t) {
                            uint32_t x = cleared;
                            for (unsigned j = 0u; j < order; ++j)
                                if ((t & (UINT32_C(1) << j)) != 0u)
                                    x |= UINT32_C(1) << positions[j];
                            independent ^= ((x + d) & mask);
                        }
                        if (got != independent)
                            return fail("modular_add_cube", width, d, subset,
                                        independent, got);
                        ++tested;
                    }
                }
            }
        }
    }
    (void)printf("integral_CUBE_CONTROLS cases=%" PRIu64
                 " modular_exhaustive_widths=4,8 status=PASS\n", tested);
    return 1;
}

static int read_cell_controllers(const char *evidence_dir, cell_context configs[256],
                                 unsigned selectors[256], uint32_t rotations[256])
{
    char path[4096];
    (void)snprintf(path, sizeof path, "%s/controller-configurations.csv", evidence_dir);
    FILE *file = fopen(path, "r");
    if (file == NULL) { perror(path); return 0; }
    char line[2048];
    if (fgets(line, sizeof line, file) == NULL) { (void)fclose(file); return 0; }
    unsigned loaded = 0u;
    while (loaded < 256u && fgets(line, sizeof line, file) != NULL) {
        unsigned config = 0u, selector = 0u, b = 0u, c = 0u, correction = 0u, rotation = 0u;
        if (MUTAVEX_SSCANF(line, "%u,%u,%x,%x,%x,%u", &config, &selector, &b, &c,
                   &correction, &rotation) != 6 || config != loaded) {
            (void)fclose(file);
            return fail("verification_controller_parse", loaded, config, 0u, loaded, config);
        }
        configs[loaded] = (cell_context){b, c};
        selectors[loaded] = selector;
        rotations[loaded] = rotation;
        ++loaded;
        for (unsigned repeat = 1u; repeat < 32u; ++repeat)
            if (fgets(line, sizeof line, file) == NULL) {
                (void)fclose(file); return fail("verification_controller_rows", loaded, repeat, 0u, 32u, repeat);
            }
    }
    (void)fclose(file);
    return loaded == 256u ? 1 : fail("verification_controller_count", loaded, 0u, 0u, 256u, loaded);
}

static int verify_cell_second_order(const char *evidence_dir)
{
    cell_context configs[256];
    unsigned selectors[256];
    uint32_t rotations[256];
    if (!read_cell_controllers(evidence_dir, configs, selectors, rotations)) return 0;
    uint64_t evaluated = 0u, xor_zero = 0u;
    for (unsigned controller = 0u; controller < 256u; ++controller) {
        for (unsigned p = 0u; p < 32u; ++p) {
            for (unsigned q = p + 1u; q < 32u; ++q) {
                const unsigned positions[2] = {p, q};
                const uint32_t base = random32();
                const uint32_t derivative = cube_eval_u32(base, positions, 2u,
                                                            function_cell, &configs[controller]);
                if (selectors[controller] != 0u) {
                    if (derivative != 0u)
                        return fail("xor_cell_second", controller, p, q, 0u, derivative);
                    ++xor_zero;
                }
                if (((derivative >> rotations[controller]) & UINT32_C(1)) != 0u)
                    return fail("cell_affine_lsb", controller, p, q, 0u,
                                (derivative >> rotations[controller]) & UINT32_C(1));
                ++evaluated;
            }
        }
    }
    (void)printf("integral_CELL_SECOND controllers=256 derivatives=%" PRIu64
                 " xor_zero=%" PRIu64 " affine_bit_checks=%" PRIu64 "\n",
                 evaluated, xor_zero, evaluated);
    return 1;
}

static unsigned final_dimension(unsigned stage, unsigned depth, uint32_t domain)
{
    if (domain == UINT32_C(0x4F555450)) return stage < depth ? stage : stage - depth;
    return stage < depth ? stage : 2u * depth - 1u - stage;
}

static void set_state_cube_member(const uint32_t base[16], uint32_t out[16],
                                  const unsigned *positions, unsigned order, uint32_t member)
{
    memcpy(out, base, 16u * sizeof(uint32_t));
    for (unsigned j = 0u; j < order; ++j)
        if ((member & (UINT32_C(1) << j)) != 0u)
            out[positions[j] >> 5] |= UINT32_C(1) << (positions[j] & 31u);
}

static void stage_dependencies(uint32_t domain, const unsigned *positions,
                               unsigned order, uint16_t stage_deps[8][16])
{
    const unsigned depth = 4u;
    uint16_t dependencies[16] = {0u};
    for (unsigned j = 0u; j < order; ++j)
        dependencies[positions[j] >> 5] |= (uint16_t)(1u << j);
    for (unsigned stage = 0u; stage < 8u; ++stage) {
        const unsigned dimension = final_dimension(stage, depth, domain);
        const uint32_t mask = UINT32_C(1) << dimension;
        for (size_t i = 0u; i < 16u; ++i) {
            if ((i & mask) != 0u) continue;
            const size_t j = i | mask;
            const uint16_t combined = (uint16_t)(dependencies[i] | dependencies[j]);
            dependencies[i] = combined;
            dependencies[j] = combined;
        }
        memcpy(stage_deps[stage], dependencies, sizeof dependencies);
    }
}

static int verify_stage_cubes(FILE *file, FILE *inputs_file)
{
    static const uint32_t domains[4] = {UINT32_C(0x494E4954), UINT32_C(0x44415441),
                                        UINT32_C(0x46494E4C), UINT32_C(0x4F555450)};
    static const unsigned orders[3] = {4u, 8u, 12u};
    uint64_t cubes = 0u, members = 0u, stage_checks = 0u;
    uint64_t deficient_zero = 0u, full_dependency_zero = 0u;
    (void)fprintf(file, "domain,order,pattern,baseline,stage,word,dependency_mask,word_xor,complete_state_xor,zero_words,nonzero_words,complete_xor_hamming_weight,zero_with_full_dependency\n");
    (void)fprintf(inputs_file, "domain,order,pattern,baseline,positions,state_words_le_hex\n");
    for (unsigned domain_index = 0u; domain_index < 4u; ++domain_index) {
        const uint32_t domain = domains[domain_index];
        for (unsigned oi = 0u; oi < 3u; ++oi) {
            const unsigned order = orders[oi];
            for (unsigned pattern = 0u; pattern < 3u; ++pattern) {
                unsigned positions[MAX_CUBE_ORDER];
                for (unsigned j = 0u; j < order; ++j) {
                    if (pattern == 0u) positions[j] = j;
                    else if (pattern == 1u) positions[j] = 32u - order + j;
                    else positions[j] = 32u * j + (j & 31u);
                }
                for (unsigned baseline = 0u; baseline < 8u; ++baseline) {
                    uint32_t base[16];
                    for (unsigned word = 0u; word < 16u; ++word) base[word] = random32();
                    for (unsigned j = 0u; j < order; ++j)
                        base[positions[j] >> 5] &= ~(UINT32_C(1) << (positions[j] & 31u));
                    (void)fprintf(inputs_file, "%08" PRIx32 ",%u,%u,%u,", domain,
                                  order, pattern, baseline);
                    for (unsigned j = 0u; j < order; ++j)
                        (void)fprintf(inputs_file, "%s%u", j == 0u ? "" : ";", positions[j]);
                    (void)fputc(',', inputs_file);
                    for (unsigned word = 0u; word < 16u; ++word)
                        (void)fprintf(inputs_file, "%08" PRIx32, base[word]);
                    (void)fputc('\n', inputs_file);
                    uint16_t stage_deps[8][16];
                    stage_dependencies(domain, positions, order, stage_deps);
                    uint32_t sums[8][16] = {{0u}};
                    const uint32_t member_count = UINT32_C(1) << order;
                    for (uint32_t member = 0u; member < member_count; ++member) {
                        uint32_t input[16], traced[16], complete[16];
                        set_state_cube_member(base, input, positions, order, member);
                        memcpy(traced, input, sizeof traced);
                        for (unsigned stage = 0u; stage < 8u; ++stage) {
                            const unsigned dimension = final_dimension(stage, 4u, domain);
                            const uint32_t pair_mask = UINT32_C(1) << dimension;
                            for (size_t i = 0u; i < 16u; ++i) {
                                if ((i & pair_mask) != 0u) continue;
                                const size_t j = i | pair_mask;
                                const uint32_t c = domain + GAMMA *
                                    (UINT32_C(1) + UINT32_C(16) * stage + (uint32_t)i);
                                const uint32_t d = domain + GAMMA *
                                    (UINT32_C(1) + UINT32_C(16) * stage + (uint32_t)j);
                                traced[i] = cell(traced[i], traced[j], c);
                                traced[j] = cell(traced[j], traced[i], d);
                            }
                            for (unsigned word = 0u; word < 16u; ++word)
                                sums[stage][word] ^= traced[word];
                        }
                        memcpy(complete, input, sizeof complete);
                        permute(complete, 16u, domain);
                        for (unsigned word = 0u; word < 16u; ++word)
                            if (complete[word] != traced[word])
                                return fail("stage_trace_final", domain, order, member,
                                            complete[word], traced[word]);
                        ++members;
                    }
                    for (unsigned stage = 0u; stage < 8u; ++stage) {
                        uint32_t complete_xor = 0u;
                        unsigned zero_words = 0u, nonzero_words = 0u;
                        for (unsigned word = 0u; word < 16u; ++word) {
                            complete_xor ^= sums[stage][word];
                            if (sums[stage][word] == 0u) ++zero_words;
                            else ++nonzero_words;
                        }
                        const unsigned complete_hamming = popcount32(complete_xor);
                        for (unsigned word = 0u; word < 16u; ++word) {
                            const uint16_t dependency = stage_deps[stage][word];
                            const int has_all = dependency == (uint16_t)((1u << order) - 1u);
                            const int full_zero = sums[stage][word] == 0u && has_all;
                            if (dependency != (uint16_t)((1u << order) - 1u) && sums[stage][word] == 0u)
                                ++deficient_zero;
                            if (full_zero) ++full_dependency_zero;
                            (void)fprintf(file,
                                          "%08" PRIx32 ",%u,%u,%u,%u,%u,%04x,%08" PRIx32
                                          ",%08" PRIx32 ",%u,%u,%u,%u\n",
                                          domain, order, pattern, baseline, stage, word,
                                          dependency, sums[stage][word], complete_xor,
                                          zero_words, nonzero_words, complete_hamming,
                                          (unsigned)full_zero);
                            ++stage_checks;
                        }
                    }
                    ++cubes;
                }
            }
        }
    }
    (void)printf("integral_STAGE_CUBES cubes=%" PRIu64 " members=%" PRIu64
                 " stage_word_records=%" PRIu64 " structural_zero_checks=%" PRIu64
                 " fully_dependent_zero_words=%" PRIu64 "\n",
                 cubes, members, stage_checks, deficient_zero, full_dependency_zero);
    return 1;
}

static void set_context_bit(uint8_t context[32], unsigned bit)
{
    context[bit >> 3] |= (uint8_t)(UINT32_C(1) << (bit & 7u));
}

static void clear_context_positions(uint8_t context[32], const unsigned *positions,
                                    unsigned order)
{
    for (unsigned j = 0u; j < order; ++j)
        context[positions[j] >> 3] &= (uint8_t)~(uint8_t)(UINT32_C(1) << (positions[j] & 7u));
}

static void make_context_cube(uint8_t context[32], const uint8_t random_base[32],
                              const unsigned *positions, unsigned order, unsigned tag)
{
    memcpy(context, random_base, 32u);
    clear_context_positions(context, positions, order);
    context[31] &= UINT8_C(0x3F);
    if ((tag & 1u) != 0u) context[31] |= UINT8_C(0x80);
    if ((tag & 2u) != 0u) context[31] |= UINT8_C(0x40);
}

static void context_cube_derivative(const uint8_t key[16], uint8_t base_context[32],
                                    const unsigned *positions, unsigned order,
                                    uint8_t derivative[32], uint64_t *calls,
                                    int *ok)
{
    memset(derivative, 0, 32u);
    const uint32_t members = UINT32_C(1) << order;
    uint8_t context[32], output[32];
    for (uint32_t member = 0u; member < members; ++member) {
        memcpy(context, base_context, 32u);
        for (unsigned j = 0u; j < order; ++j)
            if ((member & (UINT32_C(1) << j)) != 0u) set_context_bit(context, positions[j]);
        if (!integral_optimized_derive(key, 16u, context, 32u, output, sizeof output)) {
            *ok = 0;
            return;
        }
        for (unsigned byte = 0u; byte < 32u; ++byte) derivative[byte] ^= output[byte];
        ++*calls;
    }
}

static void bytes_to_words(const uint8_t bytes[32], uint32_t words[8])
{
    for (unsigned i = 0u; i < 8u; ++i)
        words[i] = (uint32_t)bytes[4u * i] | ((uint32_t)bytes[4u * i + 1u] << 8) |
                   ((uint32_t)bytes[4u * i + 2u] << 16) | ((uint32_t)bytes[4u * i + 3u] << 24);
}

static unsigned bytes_hamming(const uint8_t bytes[32])
{
    unsigned sum = 0u;
    for (unsigned i = 0u; i < 32u; ++i) sum += popcount32(bytes[i]);
    return sum;
}

static int write_context_cube(FILE *file, unsigned key_index, unsigned order,
                              unsigned pattern, unsigned baseline,
                              const unsigned *positions, const uint8_t key[16],
                              const uint8_t context[32], const uint8_t derivative[32])
{
    uint32_t words[8];
    bytes_to_words(derivative, words);
    (void)fprintf(file, "%u,%u,%u,%u,%s,%s,%u,", key_index, order, pattern, baseline,
                  "", "", 0u);
    for (unsigned j = 0u; j < 16u; ++j) (void)fprintf(file, "%02x", key[j]);
    (void)fputc(',', file);
    for (unsigned j = 0u; j < 32u; ++j) (void)fprintf(file, "%02x", context[j]);
    (void)fputc(',', file);
    for (unsigned j = 0u; j < order; ++j) (void)fprintf(file, "%s%u", j == 0u ? "" : ";", positions[j]);
    (void)fputc(',', file);
    for (unsigned j = 0u; j < 32u; ++j) (void)fprintf(file, "%02x", derivative[j]);
    (void)fprintf(file, ",%u,", bytes_hamming(derivative));
    for (unsigned j = 0u; j < 8u; ++j) (void)fprintf(file, "%s%08" PRIx32, j == 0u ? "" : ";", words[j]);
    (void)fprintf(file, ",%u\n", (unsigned)(bytes_hamming(derivative) == 0u));
    return ferror(file) == 0;
}

static int verify_context_cubes(const char *evidence_dir, FILE *repro_file)
{
    char path[4096];
    (void)snprintf(path, sizeof path, "%s/integral-context-cubes.csv", evidence_dir);
    FILE *file = fopen(path, "w");
    if (file == NULL) { perror(path); return 0; }
    (void)fprintf(file, "key_index,order,pattern,baseline,reserved_a,reserved_b,reserved_c,key_hex,context_hex,positions,derivative_hex,hamming,word_xors,complete_zero\n");
    const unsigned orders[4] = {4u, 8u, 12u, 16u};
    uint8_t keys[4][16];
    for (unsigned ki = 0u; ki < 4u; ++ki)
        for (unsigned b = 0u; b < 16u; ++b) keys[ki][b] = (uint8_t)(random64() >> 56);
    uint64_t calls = 0u, cubes = 0u, zeros = 0u, repeats = 0u, reproduced = 0u;
    int calls_ok = 1;
    for (unsigned ki = 0u; ki < 4u; ++ki) {
        for (unsigned oi = 0u; oi < 4u; ++oi) {
            const unsigned order = orders[oi];
            for (unsigned pattern = 0u; pattern < 2u; ++pattern) {
                unsigned positions[MAX_CUBE_ORDER];
                for (unsigned j = 0u; j < order; ++j)
                    positions[j] = pattern == 0u ? j : 16u * j;
                uint8_t random_base[32];
                for (unsigned j = 0u; j < 32u; ++j) random_base[j] = (uint8_t)(random64() >> 56);
                uint8_t derivatives[2][32];
                for (unsigned baseline = 0u; baseline < 2u; ++baseline) {
                    uint8_t base_context[32];
                    make_context_cube(base_context, random_base, positions, order, baseline);
                    context_cube_derivative(keys[ki], base_context, positions, order,
                                            derivatives[baseline], &calls, &calls_ok);
                    if (!calls_ok) { (void)fclose(file); return 0; }
                    if (!write_context_cube(file, ki, order, pattern, baseline,
                                            positions, keys[ki], base_context,
                                            derivatives[baseline])) {
                        (void)fclose(file); return 0;
                    }
                    ++cubes;
                    int zero = 1;
                    for (unsigned j = 0u; j < 32u; ++j) if (derivatives[baseline][j] != 0u) zero = 0;
                    if (zero) ++zeros;
                }
                const int repeated = memcmp(derivatives[0], derivatives[1], 32u) == 0;
                if (repeated) ++repeats;
                int zero0 = 1, zero1 = 1;
                for (unsigned j = 0u; j < 32u; ++j) {
                    if (derivatives[0][j] != 0u) zero0 = 0;
                    if (derivatives[1][j] != 0u) zero1 = 0;
                }
                if (zero0 || zero1 || repeated) {
                    uint8_t independent_base[32], rep0[32], rep1[32];
                    for (unsigned j = 0u; j < 32u; ++j) independent_base[j] = (uint8_t)(random64() >> 56);
                    uint8_t context0[32], context1[32];
                    make_context_cube(context0, independent_base, positions, order, 2u);
                    make_context_cube(context1, independent_base, positions, order, 3u);
                    context_cube_derivative(keys[ki], context0, positions, order, rep0, &calls, &calls_ok);
                    context_cube_derivative(keys[ki], context1, positions, order, rep1, &calls, &calls_ok);
                    if (!calls_ok) { (void)fclose(file); return 0; }
                    int rep_zero0 = 1, rep_zero1 = 1;
                    for (unsigned j = 0u; j < 32u; ++j) {
                        if (rep0[j] != 0u) rep_zero0 = 0;
                        if (rep1[j] != 0u) rep_zero1 = 0;
                    }
                    const int rep_equal = memcmp(rep0, rep1, 32u) == 0;
                    (void)fprintf(repro_file, "context,%u,%u,%u,%u,%u,%u,%u,%u\n",
                                  ki, order, pattern, (unsigned)zero0, (unsigned)zero1,
                                  (unsigned)repeated, (unsigned)(rep_zero0 && rep_zero1),
                                  (unsigned)(rep_equal));
                    ++reproduced;
                }
            }
        }
    }
    const int close_ok = fclose(file) == 0;
    (void)printf("integral_CONTEXT_CUBES cubes=%" PRIu64 " calls=%" PRIu64
                 " complete_zero=%" PRIu64 " repeated=%" PRIu64 " reproduction_campaigns=%" PRIu64 "\n",
                 cubes, calls, zeros, repeats, reproduced);
    return close_ok;
}

static uint64_t counter_member(uint64_t base, const unsigned *positions,
                              unsigned order, uint32_t member)
{
    uint64_t value = base;
    for (unsigned j = 0u; j < order; ++j)
        if ((member & (UINT32_C(1) << j)) != 0u) value |= UINT64_C(1) << positions[j];
    return value;
}

static void counter_cube_derivative(const uint32_t state[16], uint64_t base,
                                   const unsigned *positions, unsigned order,
                                   uint8_t derivative[32], uint64_t *evaluations,
                                   uint64_t *mismatches)
{
    memset(derivative, 0, 32u);
    const uint32_t members = UINT32_C(1) << order;
    for (uint32_t member = 0u; member < members; ++member) {
        const uint64_t index = counter_member(base, positions, order, member);
        uint8_t reference[32], optimized[32];
        integral_reference_output_block(state, index, reference);
        uint32_t work[16];
        memcpy(work, state, sizeof work);
        output_block_prefix(work, 16u, index, optimized, sizeof optimized, 0);
        if (memcmp(reference, optimized, 32u) != 0) ++*mismatches;
        for (unsigned byte = 0u; byte < 32u; ++byte) derivative[byte] ^= reference[byte];
        ++*evaluations;
    }
}

static int verify_counter_cubes(const char *evidence_dir)
{
    char path[4096];
    (void)snprintf(path, sizeof path, "%s/integral-counter-cubes.csv", evidence_dir);
    FILE *file = fopen(path, "w");
    if (file == NULL) { perror(path); return 0; }
    (void)fprintf(file, "key_index,order,pattern,baseline,key_hex,context_hex,base_counter,positions,derivative_hex,hamming,complete_zero\n");
    const unsigned orders[4] = {4u, 8u, 12u, 16u};
    uint64_t evaluations = 0u, mismatches = 0u, zero_count = 0u, repeated_count = 0u;
    for (unsigned ki = 0u; ki < 4u; ++ki) {
        uint8_t key[16], context[32];
        for (unsigned j = 0u; j < 16u; ++j) key[j] = (uint8_t)(random64() >> 56);
        for (unsigned j = 0u; j < 32u; ++j) context[j] = (uint8_t)(random64() >> 56);
        uint32_t bound_state[16];
        integral_reference_bind(key, context, bound_state);
        uint8_t public_zero[32];
        if (!integral_optimized_derive(key, sizeof key, context, sizeof context,
                                     public_zero, sizeof public_zero)) {
            (void)fclose(file); return fail("counter_state_public_derive", ki, 0u, 0u, 1u, 0u);
        }
        uint8_t state_zero[32];
        integral_reference_output_block(bound_state, 0u, state_zero);
        if (memcmp(public_zero, state_zero, 32u) != 0) {
            (void)fclose(file); return fail("counter_state_binding", ki, 0u, 0u, 1u, 0u);
        }
        for (unsigned oi = 0u; oi < 4u; ++oi) {
            const unsigned order = orders[oi];
            for (unsigned pattern = 0u; pattern < 2u; ++pattern) {
                unsigned positions[MAX_CUBE_ORDER];
                for (unsigned j = 0u; j < order; ++j)
                    positions[j] = pattern == 0u ? j : 4u * j;
                uint64_t random_base = random64();
                for (unsigned j = 0u; j < order; ++j)
                    random_base &= ~(UINT64_C(1) << positions[j]);
                random_base &= ~(UINT64_C(1) << 63);
                uint8_t derivatives[2][32];
                uint64_t baselines[2] = {random_base, random_base | (UINT64_C(1) << 63)};
                for (unsigned baseline = 0u; baseline < 2u; ++baseline) {
                    counter_cube_derivative(bound_state, baselines[baseline], positions,
                                            order, derivatives[baseline],
                                            &evaluations, &mismatches);
                    int zero = 1;
                    for (unsigned j = 0u; j < 32u; ++j) if (derivatives[baseline][j] != 0u) zero = 0;
                    if (zero) ++zero_count;
                    (void)fprintf(file, "%u,%u,%u,%u,", ki, order, pattern, baseline);
                    for (unsigned j = 0u; j < 16u; ++j) (void)fprintf(file, "%02x", key[j]);
                    (void)fputc(',', file);
                    for (unsigned j = 0u; j < 32u; ++j) (void)fprintf(file, "%02x", context[j]);
                    (void)fprintf(file, ",%016" PRIx64 ",", baselines[baseline]);
                    for (unsigned j = 0u; j < order; ++j) (void)fprintf(file, "%s%u", j == 0u ? "" : ";", positions[j]);
                    (void)fputc(',', file);
                    for (unsigned j = 0u; j < 32u; ++j) (void)fprintf(file, "%02x", derivatives[baseline][j]);
                    (void)fprintf(file, ",%u,%u\n", bytes_hamming(derivatives[baseline]), (unsigned)zero);
                }
                if (memcmp(derivatives[0], derivatives[1], 32u) == 0) ++repeated_count;
            }
        }
    }
    const int close_ok = fclose(file) == 0;
    (void)printf("integral_COUNTER_CUBES evaluations=%" PRIu64 " output_mismatches=%" PRIu64
                 " complete_zero=%" PRIu64 " repeated=%" PRIu64 "\n",
                 evaluations, mismatches, zero_count, repeated_count);
    return close_ok && mismatches == 0u;
}

int main(int argc, char **argv)
{
    if (argc != 2) {
        (void)fprintf(stderr, "usage: test_integral evidence-directory\n");
        return EXIT_FAILURE;
    }
    if (!verify_controls()) return EXIT_FAILURE;
    if (!verify_cell_second_order(argv[1])) return EXIT_FAILURE;
    char stage_path[4096], stage_inputs_path[4096], reproduction_path[4096];
    (void)snprintf(stage_path, sizeof stage_path, "%s/integral-stage-cubes.csv", argv[1]);
    (void)snprintf(stage_inputs_path, sizeof stage_inputs_path,
                   "%s/integral-stage-cube-inputs.csv", argv[1]);
    (void)snprintf(reproduction_path, sizeof reproduction_path,
                   "%s/integral-reproductions.csv", argv[1]);
    FILE *stage_file = fopen(stage_path, "w"), *stage_inputs_file = fopen(stage_inputs_path, "w");
    FILE *repro_file = fopen(reproduction_path, "w");
    if (stage_file == NULL || stage_inputs_file == NULL || repro_file == NULL) {
        perror("integral evidence");
        if (stage_file != NULL) (void)fclose(stage_file);
        if (stage_inputs_file != NULL) (void)fclose(stage_inputs_file);
        if (repro_file != NULL) (void)fclose(repro_file);
        return EXIT_FAILURE;
    }
    (void)fprintf(repro_file, "kind,key_index,order,pattern,original_zero0,original_zero1,original_repeated,repro_zero0,repro_zero1,repro_repeated\n");
    const int stage_ok = verify_stage_cubes(stage_file, stage_inputs_file);
    if (fclose(stage_file) != 0 || fclose(stage_inputs_file) != 0 || !stage_ok) {
        (void)fclose(repro_file); return EXIT_FAILURE;
    }
    const int context_ok = verify_context_cubes(argv[1], repro_file);
    if (!context_ok) { (void)fclose(repro_file); return EXIT_FAILURE; }
    const int counter_ok = verify_counter_cubes(argv[1]);
    if (fclose(repro_file) != 0 || !counter_ok) return EXIT_FAILURE;
    return EXIT_SUCCESS;
}

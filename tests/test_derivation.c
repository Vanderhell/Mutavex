/* This test includes the reviewed production translation unit intentionally so
 * the private cell and permutation under test are the production functions. */
#include "../src/mutavex.c"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(condition) do { if (!(condition)) { \
    fprintf(stderr, "check failed at %s:%d: %s\n", __FILE__, __LINE__, #condition); \
    abort(); \
} } while (0)

static uint32_t inverse(uint32_t y, uint32_t b, uint32_t c)
{
    const uint32_t u = (uint32_t)((uint64_t)(b ^ c) * (uint64_t)MUL);
    const uint32_t v = u ^ (u >> 16);
    const uint32_t r = v & UINT32_C(31);
    const uint32_t q = (v >> 6) & UINT32_C(31);
    const uint32_t m = UINT32_C(0) - ((v >> 5) & UINT32_C(1));
    const uint32_t d = rol32((uint32_t)(v + c), q) ^ b;
    const uint32_t z = rol32(y, UINT32_C(0) - r) ^ (d & m);
    return (uint32_t)(z - (d & ~m));
}

static uint32_t test_rng(uint32_t *s)
{
    *s ^= *s << 13;
    *s ^= *s >> 17;
    *s ^= *s << 5;
    return *s;
}

static uint32_t select_domain(size_t index)
{
    static const uint32_t domains[4] = {
        UINT32_C(0x494E4954), UINT32_C(0x44415441),
        UINT32_C(0x46494E4C), UINT32_C(0x4F555450)
    };
    return domains[index];
}

static void inverse_permute(uint32_t *s, size_t n, uint32_t domain)
{
    const unsigned depth = log2_words(n);
    for (unsigned reverse = 2u * depth; reverse > 0u; --reverse) {
        const unsigned stage = reverse - 1u;
        const unsigned dimension = domain == UINT32_C(0x4F555450) ?
            (stage < depth ? stage : stage - depth) :
            (stage < depth ? stage : 2u * depth - 1u - stage);
        const size_t mask = (size_t)1u << dimension;
        for (size_t cursor = n; cursor > 0u; --cursor) {
            const size_t i = cursor - 1u;
            if ((i & mask) != 0u) continue;
            const size_t j = i | mask;
            const uint32_t ci = domain + GAMMA * (uint32_t)(1u + n * stage + i);
            const uint32_t cj = domain + GAMMA * (uint32_t)(1u + n * stage + j);
            s[j] = inverse(s[j], s[i], cj);
            s[i] = inverse(s[i], s[j], ci);
        }
    }
}

static void check_cell_case(uint32_t a, uint32_t b, uint32_t c,
                            uint64_t counts[7][32], uint64_t *identity_count)
{
    const uint32_t u = (uint32_t)((uint64_t)(b ^ c) * (uint64_t)MUL);
    const uint32_t v = u ^ (u >> 16);
    const uint32_t r = v & UINT32_C(31);
    const uint32_t q = (v >> 6) & UINT32_C(31);
    const uint32_t selector = (v >> 5) & UINT32_C(1);
    const uint32_t d = rol32((uint32_t)(v + c), q) ^ b;
    const uint32_t y = cell(a, b, c);
    CHECK(inverse(y, b, c) == a);
    CHECK(cell(inverse(a, b, c), b, c) == a);
    ++counts[0][selector];
    ++counts[1][r];
    ++counts[2][q];
    if (r == 0u) ++counts[3][0];
    if (q == 0u) ++counts[4][0];
    if (!selector && (uint64_t)a + (uint64_t)d > UINT32_MAX) ++counts[5][0];
    const uint32_t inverse_z = rol32(y, UINT32_C(0) - r) ^ (d & (UINT32_C(0) - selector));
    if (inverse_z < (d & ~(UINT32_C(0) - selector))) ++counts[6][0];
    if (b == c) {
        CHECK(y == a);
        ++*identity_count;
    }
}

int main(void)
{
    uint32_t seed = UINT32_C(0x4D565631);
    const uint32_t edges[] = {0u, UINT32_MAX, UINT32_C(0xAAAAAAAA), UINT32_C(0x55555555)};
    uint64_t coverage[7][32] = {{0}};
    uint64_t identity_count = 0;
    uint64_t case_count = 0;

    for (size_t a = 0; a < 4u; ++a) for (size_t b = 0; b < 4u; ++b)
        for (size_t c = 0; c < 4u; ++c) {
            check_cell_case(edges[a], edges[b], edges[c], coverage, &identity_count);
            ++case_count;
        }
    uint64_t targeted_cases = 0;
    for (uint32_t selector = 0; selector < 2u; ++selector) {
        for (uint32_t rotation = 0; rotation < 32u; ++rotation) {
            int found = 0;
            for (unsigned attempt = 0; attempt < 200000u && !found; ++attempt) {
                const uint32_t b = test_rng(&seed), c = test_rng(&seed);
                const uint32_t u = (uint32_t)((uint64_t)(b ^ c) * (uint64_t)MUL);
                const uint32_t v = u ^ (u >> 16);
                if (((v >> 5) & 1u) == selector && (v & 31u) == rotation) {
                    check_cell_case(UINT32_MAX, b, c, coverage, &identity_count);
                    ++case_count;
                    ++targeted_cases;
                    found = 1;
                }
            }
            CHECK(found);
        }
        for (uint32_t rotation = 0; rotation < 32u; ++rotation) {
            int found = 0;
            for (unsigned attempt = 0; attempt < 200000u && !found; ++attempt) {
                const uint32_t b = test_rng(&seed), c = test_rng(&seed);
                const uint32_t u = (uint32_t)((uint64_t)(b ^ c) * (uint64_t)MUL);
                const uint32_t v = u ^ (u >> 16);
                if (((v >> 5) & 1u) == selector && ((v >> 6) & 31u) == rotation) {
                    check_cell_case(UINT32_MAX, b, c, coverage, &identity_count);
                    ++case_count;
                    ++targeted_cases;
                    found = 1;
                }
            }
            CHECK(found);
        }
    }
    {
        int found = 0;
        for (unsigned attempt = 0; attempt < 200000u && !found; ++attempt) {
            const uint32_t b = test_rng(&seed), c = test_rng(&seed);
            const uint32_t u = (uint32_t)((uint64_t)(b ^ c) * (uint64_t)MUL);
            const uint32_t v = u ^ (u >> 16);
            const uint32_t d = rol32((uint32_t)(v + c), (v >> 6) & 31u) ^ b;
            if (((v >> 5) & 1u) == 0u && d != 0u) {
                check_cell_case(UINT32_MAX, b, c, coverage, &identity_count);
                ++case_count;
                ++targeted_cases;
                found = 1;
            }
        }
        CHECK(found);
    }
    for (uint64_t i = 0; i < UINT64_C(100000); ++i) {
        const uint32_t a = test_rng(&seed);
        const uint32_t b = test_rng(&seed);
        const uint32_t c = (i % 257u == 0u) ? b : test_rng(&seed);
        check_cell_case(a, b, c, coverage, &identity_count);
        ++case_count;
    }
    CHECK(coverage[0][0] > 0u && coverage[0][1] > 0u);
    for (size_t rotation = 0; rotation < 32u; ++rotation) {
        CHECK(coverage[1][rotation] > 0u);
        CHECK(coverage[2][rotation] > 0u);
    }
    CHECK(coverage[3][0] > 0u && coverage[4][0] > 0u);
    CHECK(coverage[5][0] > 0u);
    CHECK(coverage[6][0] > 0u);
    CHECK(identity_count >= 4u + UINT64_C(100000) / 257u);
    printf("CELL_NATIVE cases=%llu targeted_cases=%llu selector0=%llu selector1=%llu r0=%llu q0=%llu add_overflow=%llu inverse_sub_underflow=%llu identity=%llu\n",
           (unsigned long long)case_count,
           (unsigned long long)targeted_cases,
           (unsigned long long)coverage[0][0], (unsigned long long)coverage[0][1],
           (unsigned long long)coverage[3][0], (unsigned long long)coverage[4][0],
           (unsigned long long)coverage[5][0], (unsigned long long)coverage[6][0],
           (unsigned long long)identity_count);
    printf("CELL_NATIVE_ROTATIONS");
    for (size_t rotation = 0; rotation < 32u; ++rotation)
        printf(" %llu/%llu", (unsigned long long)coverage[1][rotation],
               (unsigned long long)coverage[2][rotation]);
    putchar('\n');

    const size_t widths[] = {16u, 32u, 64u, 128u};
    uint64_t perm_cases = 0;
    for (size_t w = 0; w < 4u; ++w) for (size_t domain_index = 0; domain_index < 4u; ++domain_index)
        for (size_t trial = 0; trial < 100u; ++trial) {
            uint32_t original[MAX_WORDS], forward[MAX_WORDS], reverse[MAX_WORDS];
            for (size_t i = 0; i < widths[w]; ++i)
                original[i] = forward[i] = reverse[i] = test_rng(&seed);
            const uint32_t domain = select_domain(domain_index);
            permute(forward, widths[w], domain);
            inverse_permute(forward, widths[w], domain);
            CHECK(memcmp(original, forward, widths[w] * sizeof(uint32_t)) == 0);
            inverse_permute(reverse, widths[w], domain);
            permute(reverse, widths[w], domain);
            CHECK(memcmp(original, reverse, widths[w] * sizeof(uint32_t)) == 0);
            ++perm_cases;
        }
    CHECK(perm_cases == 1600u);
    printf("PERM_NATIVE cases=%llu widths=16,32,64,128 domains=4 identities=2\n",
           (unsigned long long)perm_cases);

    {
        uint8_t key[16] = {0}, byte = 0;
        uint8_t output[8] = {1, 2, 3, 4, 5, 6, 7, 8};
        const uint8_t preserved[8] = {1, 2, 3, 4, 5, 6, 7, 8};
        CHECK(!mutavex_derive(NULL, 16u, NULL, 0u, output, sizeof output));
        CHECK(!mutavex_derive(key, 16u, NULL, 1u, output, sizeof output));
        CHECK(!mutavex_derive(key, 16u, &byte, 0u, NULL, 1u));
        CHECK(!mutavex_derive(key, 17u, NULL, 0u, output, sizeof output));
#if SIZE_MAX > UINT32_MAX
        CHECK(!mutavex_derive(key, 16u, &byte, (size_t)UINT32_MAX + 1u,
                              output, sizeof output));
#endif
        CHECK(memcmp(output, preserved, sizeof output) == 0);
        CHECK(mutavex_derive(key, 16u, NULL, 0u, NULL, 0u));
    }
    puts("NATIVE_ARGUMENTS invalid_rejection_and_preservation=PASS");
    return 0;
}

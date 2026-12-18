#include "mutavex.h"

#include <limits.h>
#include <string.h>

#if defined(MUTAVEX_USE_AVX2) && MUTAVEX_USE_AVX2
#include <immintrin.h>
#if defined(_MSC_VER)
#include <intrin.h>
#endif
#endif

#define GAMMA UINT32_C(0x9E3779B9)
#define MUL UINT32_C(0x9E3779B1)
#define MAX_WORDS 128u

#if defined(_MSC_VER)
#define MUTAVEX_NOINLINE __declspec(noinline)
#elif defined(__GNUC__) || defined(__clang__)
#define MUTAVEX_NOINLINE __attribute__((noinline))
#else
#define MUTAVEX_NOINLINE
#endif

static inline void secure_zero_words32(uint32_t *buffer, size_t words)
{
    volatile uint32_t *p = (volatile uint32_t *)(void *)buffer;
    while (words >= 4u) {
        p[0] = UINT32_C(0);
        p[1] = UINT32_C(0);
        p[2] = UINT32_C(0);
        p[3] = UINT32_C(0);
        p += 4;
        words -= 4u;
    }
    while (words != 0u) {
        *p = UINT32_C(0);
        ++p;
        --words;
    }
}

#if defined(MUTAVEX_USE_AVX2) && MUTAVEX_USE_AVX2
static inline void secure_zero_vectors256(void *buffer, size_t vectors)
{
    const __m256i zero = _mm256_setzero_si256();
    unsigned char *p = (unsigned char *)buffer;
    while (vectors >= 4u) {
        _mm256_storeu_si256((__m256i *)(void *)(p + 0u), zero);
        _mm256_storeu_si256((__m256i *)(void *)(p + 32u), zero);
        _mm256_storeu_si256((__m256i *)(void *)(p + 64u), zero);
        _mm256_storeu_si256((__m256i *)(void *)(p + 96u), zero);
        p += 128u;
        vectors -= 4u;
    }
    while (vectors != 0u) {
        _mm256_storeu_si256((__m256i *)(void *)p, zero);
        p += 32u;
        --vectors;
    }
#if defined(_MSC_VER)
    _ReadWriteBarrier();
#elif defined(__GNUC__) || defined(__clang__)
    __asm__ __volatile__("" : : "r"(buffer) : "memory");
#endif
}

static inline void secure_zero_state(uint32_t *buffer, size_t words)
{
    secure_zero_vectors256(buffer, words / 8u);
}
#else
static inline void secure_zero_state(uint32_t *buffer, size_t words)
{
    secure_zero_words32(buffer, words);
}
#endif

#ifndef MUTAVEX_DIRECT_PAIR_TRAVERSAL
#define MUTAVEX_DIRECT_PAIR_TRAVERSAL 1
#endif

#if MUTAVEX_DIRECT_PAIR_TRAVERSAL != 0 && MUTAVEX_DIRECT_PAIR_TRAVERSAL != 1
#error "MUTAVEX_DIRECT_PAIR_TRAVERSAL must be zero or one"
#endif

#ifndef MUTAVEX_USE_AVX2
#define MUTAVEX_USE_AVX2 0
#endif

#ifndef MUTAVEX_OUTPUT_PRECOMPUTATION
#define MUTAVEX_OUTPUT_PRECOMPUTATION 1
#endif

#ifndef MUTAVEX_PACKED_SMALL_DIMENSIONS
#define MUTAVEX_PACKED_SMALL_DIMENSIONS 1
#endif



#ifndef MUTAVEX_DIRECT_SERIALIZATION
#define MUTAVEX_DIRECT_SERIALIZATION 1
#endif

#if MUTAVEX_USE_AVX2 && !MUTAVEX_DIRECT_PAIR_TRAVERSAL
#error "AVX2 requires the canonical scalar backend"
#endif

#ifdef MUTAVEX_TEST_INSTRUMENT
static struct {
    uint64_t scalar_cells;
    uint64_t vector_calls;
    uint64_t vector_lanes;
    uint64_t scalar_fallback_cells;
    uint64_t logical_cells;
    uint64_t precompute_cells;
    uint64_t dynamic_cells;
    uint64_t stage_cells[32];
} test_counts;
#endif

static uint32_t rol32(uint32_t x, uint32_t r)
{
    const uint32_t left = r & UINT32_C(31);
    const uint32_t right = (UINT32_C(0) - left) & UINT32_C(31);
    return (uint32_t)((uint32_t)(x << left) | (uint32_t)(x >> right));
}

static uint32_t load_le32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static void store_le32(uint8_t *p, uint32_t x)
{
    p[0] = (uint8_t)x;
    p[1] = (uint8_t)(x >> 8);
    p[2] = (uint8_t)(x >> 16);
    p[3] = (uint8_t)(x >> 24);
}

static void store_le32_prefix(uint8_t *p, uint32_t x, size_t count)
{
    if (count == 4u) {
        store_le32(p, x);
        return;
    }
    for (size_t i = 0u; i < count; ++i)
        p[i] = (uint8_t)(x >> (unsigned)(8u * i));
}

static inline uint32_t cell(uint32_t a, uint32_t b, uint32_t c)
{
#ifdef MUTAVEX_TEST_INSTRUMENT
    ++test_counts.scalar_cells;
#endif
    const uint32_t u = (uint32_t)((uint64_t)(b ^ c) * (uint64_t)MUL);
    const uint32_t v = u ^ (u >> 16);
    const uint32_t r = v & UINT32_C(31);
    const uint32_t q = (v >> 6) & UINT32_C(31);
    const uint32_t m = UINT32_C(0) - ((v >> 5) & UINT32_C(1));
    const uint32_t d = rol32((uint32_t)(v + c), q) ^ b;
    uint32_t z = (uint32_t)(a + (d & ~m));
    z ^= d & m;
    return rol32(z, r);
}

static unsigned log2_words(size_t n)
{
    unsigned d = 0;
    while (((size_t)1u << d) < n) ++d;
    return d;
}

static unsigned permutation_dimension(unsigned stage, unsigned depth, uint32_t domain)
{
    if (domain == UINT32_C(0x4F555450))
        return stage < depth ? stage : stage - depth;
    return stage < depth ? stage : 2u * depth - 1u - stage;
}

#if MUTAVEX_DIRECT_PAIR_TRAVERSAL
/* Counter-independent OUT subgraphs. Their intervals are disjoint and the
 * final two state words are never touched here. */
#if MUTAVEX_OUTPUT_PRECOMPUTATION
#if !MUTAVEX_USE_AVX2 || !MUTAVEX_PACKED_SMALL_DIMENSIONS
static void precompute_out_scalar(uint32_t *s, size_t n)
{
    const unsigned depth = log2_words(n);
    for (unsigned d = 1u; d < depth; ++d) {
        const size_t m = (size_t)1u << d;
        const size_t begin = n - 2u*m;
        const size_t end = n - m;
        for (unsigned h = 0u; h < d; ++h) {
            const size_t distance = (size_t)1u << h;
            for (size_t base = begin; base < end; base += 2u*distance) {
                for (size_t off = 0; off < distance; ++off) {
                    const size_t i = base+off, j = i+distance;
                    const uint32_t c = UINT32_C(0x4F555450) + GAMMA*(uint32_t)(1u+n*h+i);
                    const uint32_t e = c + GAMMA*(uint32_t)distance;
                    const uint32_t a = cell(s[i],s[j],c);
                    const uint32_t b = cell(s[j],a,e);
#ifdef MUTAVEX_TEST_INSTRUMENT
                    test_counts.logical_cells += 2u;
                    test_counts.precompute_cells += 2u;
#endif
                    s[i]=a; s[j]=b;
                }
            }
        }
    }
}
#endif
#endif

#if !MUTAVEX_USE_AVX2
static void permute_out_dynamic_scalar(uint32_t *s, size_t n)
{
    const unsigned depth=log2_words(n);
    for(unsigned d=0u;d<depth;++d){
        const size_t m=(size_t)1u<<d, begin=n-2u*m;
        for(size_t i=begin;i<begin+m;++i){
            const size_t j=i+m;
            const uint32_t c=UINT32_C(0x4F555450)+GAMMA*(uint32_t)(1u+n*d+i);
            const uint32_t e=c+GAMMA*(uint32_t)m;
            const uint32_t a=cell(s[i],s[j],c);
            const uint32_t b=cell(s[j],a,e);
#ifdef MUTAVEX_TEST_INSTRUMENT
            test_counts.logical_cells += 2u;
            test_counts.dynamic_cells += 2u;
#endif
            s[i]=a;s[j]=b;
        }
    }
}
#endif
#endif

#if MUTAVEX_DIRECT_PAIR_TRAVERSAL && !MUTAVEX_USE_AVX2
static inline void permute_stage_scalar(uint32_t *s, size_t n, uint32_t domain,
                                        unsigned stage, unsigned dimension)
{
#ifdef MUTAVEX_TEST_INSTRUMENT
    test_counts.logical_cells += (uint64_t)n;
    test_counts.stage_cells[stage] += (uint64_t)n;
#endif
    const size_t m = (size_t)1u << dimension;
    const uint32_t stage_constant = domain + GAMMA * (uint32_t)(1u + n * stage);
    const uint32_t pair_delta = GAMMA * (uint32_t)m;
    for (size_t base = 0; base < n; base += 2u * m) {
        uint32_t c = stage_constant + GAMMA * (uint32_t)base;
        for (size_t offset = 0; offset < m; ++offset) {
            const size_t i = base + offset;
            const size_t j = i + m;
            const uint32_t e = c + pair_delta;
            const uint32_t a = cell(s[i], s[j], c);
            const uint32_t b = cell(s[j], a, e);
            s[i] = a;
            s[j] = b;
            c += GAMMA;
        }
    }
}

#if !MUTAVEX_USE_AVX2
static void permute_out_pruned_scalar(uint32_t *s, size_t n, size_t k, int prepared)
{
    const unsigned depth = log2_words(n);
    if (prepared) permute_out_dynamic_scalar(s, n);
    else for (unsigned stage = 0; stage < depth; ++stage)
        permute_stage_scalar(s, n, UINT32_C(0x4F555450), stage, stage);
    for (unsigned dimension = 0; dimension < depth; ++dimension) {
        const unsigned stage = depth + dimension;
        const size_t m = (size_t)1u << dimension;
        const size_t limit = m < k ? m : k;
        const uint32_t stage_constant = UINT32_C(0x4F555450) +
            GAMMA * (uint32_t)(1u + n * stage);
        const uint32_t pair_delta = GAMMA * (uint32_t)m;
        for (size_t base = 0; base < n; base += 2u * m) {
            uint32_t c = stage_constant + GAMMA * (uint32_t)base;
            for (size_t offset = 0; offset < limit; ++offset) {
                const size_t i = base + offset;
                const size_t j = i + m;
                const uint32_t old_b = s[j];
                const uint32_t a = cell(s[i], old_b, c);
#ifdef MUTAVEX_TEST_INSTRUMENT
                ++test_counts.logical_cells;
                ++test_counts.stage_cells[stage];
#endif
                s[i] = a;
                if (offset + m < k) {
#ifdef MUTAVEX_TEST_INSTRUMENT
                    ++test_counts.logical_cells;
                    ++test_counts.stage_cells[stage];
#endif
                    s[j] = cell(old_b, a, c + pair_delta);
                }
                c += GAMMA;
            }
        }
    }
}
#endif
#endif

#if MUTAVEX_USE_AVX2
static inline __m256i cell_vector(__m256i a, __m256i b, __m256i c)
{
#ifdef MUTAVEX_TEST_INSTRUMENT
    ++test_counts.vector_calls;
    test_counts.vector_lanes += 8u;
#endif
    const __m256i mul = _mm256_set1_epi32((int)MUL);
    const __m256i u = _mm256_mullo_epi32(_mm256_xor_si256(b, c), mul);
    const __m256i v = _mm256_xor_si256(u, _mm256_srli_epi32(u, 16));
    const __m256i r = _mm256_and_si256(v, _mm256_set1_epi32(31));
    const __m256i q = _mm256_and_si256(_mm256_srli_epi32(v, 6), _mm256_set1_epi32(31));
    const __m256i bit = _mm256_and_si256(_mm256_srli_epi32(v, 5), _mm256_set1_epi32(1));
    const __m256i mask = _mm256_sub_epi32(_mm256_setzero_si256(), bit);
    const __m256i neg_r = _mm256_and_si256(_mm256_sub_epi32(_mm256_setzero_si256(), r), _mm256_set1_epi32(31));
    const __m256i neg_q = _mm256_and_si256(_mm256_sub_epi32(_mm256_setzero_si256(), q), _mm256_set1_epi32(31));
    const __m256i rot = _mm256_xor_si256(
        _mm256_or_si256(_mm256_sllv_epi32(_mm256_add_epi32(v, c), q),
                        _mm256_srlv_epi32(_mm256_add_epi32(v, c), neg_q)), b);
    const __m256i addend = _mm256_andnot_si256(mask, rot);
    const __m256i z = _mm256_xor_si256(_mm256_add_epi32(a, addend), _mm256_and_si256(rot, mask));
    return _mm256_or_si256(_mm256_sllv_epi32(z, r), _mm256_srlv_epi32(z, neg_r));
}

/* Small-dimension stages operate on one independent 16-word group. Keeping
 * both halves resident lets adjacent dimensions consume the prior result. */
#if MUTAVEX_PACKED_SMALL_DIMENSIONS
/* Packed small-dimension stage, retained for the production default path. */
static inline void permute_small_group_avx2(uint32_t *s, size_t base,
                                             uint32_t stage_constant,
                                             unsigned dimension)
{
    __m256i p, pinv;
    switch (dimension) {
    case 0u:
        p = _mm256_setr_epi32(0,2,4,6,1,3,5,7);
        pinv = _mm256_setr_epi32(0,4,1,5,2,6,3,7);
        break;
    case 1u:
        p = _mm256_setr_epi32(0,1,4,5,2,3,6,7);
        pinv = p;
        break;
    default:
        p = _mm256_setr_epi32(0,1,2,3,4,5,6,7);
        pinv = p;
        break;
    }
    const size_t m = (size_t)1u << dimension;
    uint32_t cv[8], ev[8];
    for (size_t lane = 0u; lane < 8u; ++lane) {
        const size_t i = base + ((lane >> dimension) << (dimension + 1u))
                       + (lane & (m - 1u));
        cv[lane] = stage_constant + GAMMA * (uint32_t)i;
        ev[lane] = cv[lane] + GAMMA * (uint32_t)m;
    }
    const __m256i c = _mm256_loadu_si256((const __m256i *)(const void *)cv);
    const __m256i e = _mm256_loadu_si256((const __m256i *)(const void *)ev);
    const __m256i x0 = _mm256_loadu_si256((const __m256i *)(const void *)(s + base));
    const __m256i x1 = _mm256_loadu_si256((const __m256i *)(const void *)(s + base + 8u));
    const __m256i t0 = dimension == 2u ? x0 : _mm256_permutevar8x32_epi32(x0, p);
    const __m256i t1 = dimension == 2u ? x1 : _mm256_permutevar8x32_epi32(x1, p);
    const __m256i a = _mm256_permute2x128_si256(t0, t1, 0x20);
    const __m256i b = _mm256_permute2x128_si256(t0, t1, 0x31);
    const __m256i a1 = cell_vector(a, b, c);
    const __m256i b1 = cell_vector(b, a1, e);
    const __m256i u0 = _mm256_permute2x128_si256(a1, b1, 0x20);
    const __m256i u1 = _mm256_permute2x128_si256(a1, b1, 0x31);
    const __m256i y0 = dimension == 2u ? u0 : _mm256_permutevar8x32_epi32(u0, pinv);
    const __m256i y1 = dimension == 2u ? u1 : _mm256_permutevar8x32_epi32(u1, pinv);
    _mm256_storeu_si256((__m256i *)(void *)(s + base), y0);
    _mm256_storeu_si256((__m256i *)(void *)(s + base + 8u), y1);
}
#endif

#if MUTAVEX_OUTPUT_PRECOMPUTATION
static void precompute_out_avx2(uint32_t *s, size_t n)
{
    const unsigned depth = log2_words(n);
    for (unsigned d = 1u; d < depth; ++d) {
        const size_t m = (size_t)1u << d;
        const size_t begin = n - 2u*m, end = n - m;
        unsigned h = 0u;
#if MUTAVEX_PACKED_SMALL_DIMENSIONS
        if (d >= 4u) {
            for (; h < 3u; ++h) {
                const uint32_t sc = UINT32_C(0x4F555450)
                                  + GAMMA * (uint32_t)(1u + n*h);
                for (size_t base = begin; base < end; base += 16u)
                    permute_small_group_avx2(s, base, sc, h);
#ifdef MUTAVEX_TEST_INSTRUMENT
                test_counts.logical_cells += (uint64_t)(end - begin);
                test_counts.precompute_cells += (uint64_t)(end - begin);
#endif
            }
        }
#endif
        for (; h < d; ++h) {
            const size_t distance = (size_t)1u << h;
            const uint32_t sc = UINT32_C(0x4F555450)
                              + GAMMA * (uint32_t)(1u + n*h);
            for (size_t base = begin; base < end; base += 2u*distance) {
                for (size_t off = 0u; off < distance; ++off) {
                    const size_t i = base + off, j = i + distance;
                    const uint32_t c = sc + GAMMA * (uint32_t)i;
                    const uint32_t e = c + GAMMA * (uint32_t)distance;
                    const uint32_t a = cell(s[i], s[j], c);
                    const uint32_t b = cell(s[j], a, e);
#ifdef MUTAVEX_TEST_INSTRUMENT
                    test_counts.logical_cells += 2u;
                    test_counts.precompute_cells += 2u;
#endif
                    s[i] = a; s[j] = b;
                }
            }
        }
    }
}
#endif

static void permute_stage_avx2(uint32_t *s, size_t n, uint32_t domain,
                               unsigned stage, unsigned dimension);

static void permute_out_dynamic_avx2(uint32_t *s, size_t n)
{
    const unsigned depth = log2_words(n);
    for (unsigned d = 0u; d < depth; ++d) {
            const size_t m = (size_t)1u << d, begin = n - 2u*m;
            const uint32_t sc = UINT32_C(0x4F555450) + GAMMA*(uint32_t)(1u+n*d);
            if (m >= 8u) {
                for (size_t i = begin; i < begin + m; i += 8u) {
                    uint32_t cv[8], ev[8];
                    for (size_t lane = 0u; lane < 8u; ++lane) {
                        cv[lane] = sc + GAMMA*(uint32_t)(i+lane);
                        ev[lane] = cv[lane] + GAMMA*(uint32_t)m;
                    }
                    const __m256i a0 = _mm256_loadu_si256((const __m256i *)(const void *)(s+i));
                    const __m256i b0 = _mm256_loadu_si256((const __m256i *)(const void *)(s+i+m));
                    const __m256i c = _mm256_loadu_si256((const __m256i *)(const void *)cv);
                    const __m256i e = _mm256_loadu_si256((const __m256i *)(const void *)ev);
                    const __m256i a1 = cell_vector(a0,b0,c);
                    const __m256i b1 = cell_vector(b0,a1,e);
#ifdef MUTAVEX_TEST_INSTRUMENT
                    test_counts.logical_cells += 16u;
                    test_counts.dynamic_cells += 16u;
#endif
                    _mm256_storeu_si256((__m256i *)(void *)(s+i),a1);
                    _mm256_storeu_si256((__m256i *)(void *)(s+i+m),b1);
                }
            } else {
                for (size_t i = begin; i < begin+m; ++i) {
                    const uint32_t c = sc + GAMMA*(uint32_t)i;
                    const uint32_t a = cell(s[i],s[i+m],c);
                    const uint32_t b = cell(s[i+m],a,c+GAMMA*(uint32_t)m);
#ifdef MUTAVEX_TEST_INSTRUMENT
                    test_counts.logical_cells += 2u;
                    test_counts.dynamic_cells += 2u;
#endif
                    s[i] = a; s[i+m] = b;
                }
            }
    }
}

static void permute_out_pruned_avx2(uint32_t *s, size_t n, size_t k, int prepared)
{
    const unsigned depth = log2_words(n);
    if (prepared) {
        permute_out_dynamic_avx2(s,n);
    } else {
        for (unsigned stage = 0; stage < depth; ++stage)
            permute_stage_avx2(s, n, UINT32_C(0x4F555450), stage, stage);
    }
    for (unsigned dimension = 0; dimension < depth; ++dimension) {
        const unsigned stage = depth + dimension;
        const size_t m = (size_t)1u << dimension;
        const size_t limit = m < k ? m : k;
        const uint32_t stage_constant = UINT32_C(0x4F555450) + GAMMA * (uint32_t)(1u + n * stage);
        const uint32_t pair_delta = GAMMA * (uint32_t)m;
        for (size_t base = 0; base < n; base += 2u * m) {
            size_t offset = 0;
            /* This vector path relies on the fixed eight-word extraction prefix. */
            if (m >= 8u && limit == 8u) {
                const size_t i = base;
                const size_t j = i + m;
                uint32_t cv[8];
                for (size_t lane = 0; lane < 8u; ++lane) {
                    cv[lane] = stage_constant + GAMMA * (uint32_t)(i + lane);
                }
                const __m256i a = _mm256_loadu_si256((const __m256i *)(const void *)(s + i));
                const __m256i b = _mm256_loadu_si256((const __m256i *)(const void *)(s + j));
                const __m256i c = _mm256_loadu_si256((const __m256i *)(const void *)cv);
                const __m256i a1 = cell_vector(a, b, c);
#ifdef MUTAVEX_TEST_INSTRUMENT
                test_counts.logical_cells += 8u;
                test_counts.stage_cells[stage] += 8u;
#endif
                _mm256_storeu_si256((__m256i *)(void *)(s + i), a1);
                offset = 8u;
            }
            for (; offset < limit; ++offset) {
                const size_t i = base + offset, j = i + m;
                const uint32_t c = stage_constant + GAMMA * (uint32_t)i;
                const uint32_t old_b = s[j];
                const uint32_t a = cell(s[i], old_b, c);
#ifdef MUTAVEX_TEST_INSTRUMENT
                ++test_counts.logical_cells;
                ++test_counts.stage_cells[stage];
#endif
                s[i] = a;
                if (offset + m < k) {
#ifdef MUTAVEX_TEST_INSTRUMENT
                    ++test_counts.logical_cells;
                    ++test_counts.stage_cells[stage];
#endif
                    s[j] = cell(old_b, a, c + pair_delta);
                }
            }
        }
    }
}

static MUTAVEX_NOINLINE void output_batch8_avx2(const uint32_t *state, size_t n,
                                                uint64_t index, uint8_t *output,
                                                size_t remaining, int prepared)
{
#if MUTAVEX_DIRECT_SERIALIZATION
    (void)remaining;
#endif
    __m256i z[MAX_WORDS];
    const unsigned depth = log2_words(n);
    for (size_t word = 0; word < n; ++word)
        z[word] = _mm256_set1_epi32((int)state[word]);
    uint32_t low[8], high[8];
    for (size_t lane = 0; lane < 8u; ++lane) {
        const uint64_t counter = index + (uint64_t)lane;
        low[lane] = (uint32_t)counter;
        high[lane] = (uint32_t)(counter >> 32);
    }
    z[n - 2u] = _mm256_xor_si256(z[n - 2u], _mm256_loadu_si256((const __m256i *)(const void *)low));
    z[n - 1u] = _mm256_xor_si256(z[n - 1u], _mm256_loadu_si256((const __m256i *)(const void *)high));
    if (prepared) {
        for (unsigned d = 0; d < depth; ++d) {
            const size_t m = (size_t)1u << d, begin = n - 2u*m;
            const uint32_t sc = UINT32_C(0x4F555450) + GAMMA * (uint32_t)(1u + n*d);
            for (size_t i = begin; i < begin + m; ++i) {
                const size_t j = i + m;
                const __m256i c = _mm256_set1_epi32((int)(sc + GAMMA*(uint32_t)i));
                const __m256i e = _mm256_set1_epi32((int)(sc + GAMMA*(uint32_t)j));
                const __m256i a = cell_vector(z[i], z[j], c);
                const __m256i b = cell_vector(z[j], a, e);
#ifdef MUTAVEX_TEST_INSTRUMENT
                test_counts.logical_cells += 16u;
                test_counts.dynamic_cells += 16u;
#endif
                z[i] = a; z[j] = b;
            }
        }
    } else for (unsigned stage = 0; stage < depth; ++stage) {
        const size_t m = (size_t)1u << stage;
        const uint32_t sc = UINT32_C(0x4F555450) + GAMMA * (uint32_t)(1u + n * stage);
        for (size_t base = 0; base < n; base += 2u * m)
            for (size_t off = 0; off < m; ++off) {
                const size_t i = base + off, j = i + m;
                const __m256i c = _mm256_set1_epi32((int)(sc + GAMMA * (uint32_t)i));
                const __m256i e = _mm256_set1_epi32((int)(sc + GAMMA * (uint32_t)j));
                const __m256i a = cell_vector(z[i], z[j], c);
                const __m256i b = cell_vector(z[j], a, e);
#ifdef MUTAVEX_TEST_INSTRUMENT
                test_counts.logical_cells += 16u;
#endif
                z[i] = a; z[j] = b;
            }
    }
    for (unsigned dimension = 0; dimension < depth; ++dimension) {
        const unsigned stage = depth + dimension;
        const size_t m = (size_t)1u << dimension;
        const size_t limit = m < 8u ? m : 8u;
        const uint32_t sc = UINT32_C(0x4F555450) + GAMMA * (uint32_t)(1u + n * stage);
        for (size_t base = 0; base < n; base += 2u * m)
            for (size_t off = 0; off < limit; ++off) {
                const size_t i = base + off, j = i + m;
                const uint32_t cword = sc + GAMMA * (uint32_t)i;
                const __m256i c = _mm256_set1_epi32((int)cword);
                const __m256i a = cell_vector(z[i], z[j], c);
                z[i] = a;
#ifdef MUTAVEX_TEST_INSTRUMENT
                test_counts.logical_cells += 8u;
#endif
                if (off + m < 8u) {
                    const __m256i e = _mm256_set1_epi32((int)(cword + GAMMA * (uint32_t)m));
                    z[j] = cell_vector(z[j], a, e);
#ifdef MUTAVEX_TEST_INSTRUMENT
                    test_counts.logical_cells += 8u;
#endif
                }
            }
    }
#if MUTAVEX_DIRECT_SERIALIZATION
    uint32_t values[8];
    for (size_t word = 0u; word < 8u; ++word) {
        _mm256_storeu_si256((__m256i *)(void *)values, z[word]);
        for (size_t lane = 0u; lane < 8u; ++lane)
            store_le32_prefix(output + lane * 32u + word * 4u, values[lane], 4u);
    }
    secure_zero_words32(values, 8u);
#else
    uint32_t values[8];
    for (size_t lane = 0u; lane < 8u; ++lane) {
        for (size_t word = 0u; word < 8u; ++word) {
            _mm256_storeu_si256((__m256i *)(void *)values, z[word]);
            const size_t block_offset = lane * 32u + word * 4u;
            if (block_offset < remaining) {
                const size_t count = remaining - block_offset < 4u ? remaining - block_offset : 4u;
                store_le32_prefix(output + block_offset, values[lane], count);
            }
        }
    }
    secure_zero_words32(values, 8u);
#endif
    secure_zero_vectors256(z, n);
}

static void permute_stage_avx2(uint32_t *s, size_t n, uint32_t domain,
                               unsigned stage, unsigned dimension)
{
#ifdef MUTAVEX_TEST_INSTRUMENT
    test_counts.logical_cells += (uint64_t)n;
    test_counts.stage_cells[stage] += (uint64_t)n;
#endif
    const size_t m = (size_t)1u << dimension;
    const uint32_t stage_constant = domain + GAMMA * (uint32_t)(1u + n * stage);
    if (dimension >= 3u) {
        const uint32_t pair_delta = GAMMA * (uint32_t)m;
        for (size_t base = 0; base < n; base += 2u * m) {
            for (size_t off = 0; off < m; off += 8u) {
                const size_t i = base + off;
                const size_t j = i + m;
                const __m256i a = _mm256_loadu_si256((const __m256i *)(const void *)(s + i));
                const __m256i b = _mm256_loadu_si256((const __m256i *)(const void *)(s + j));
                const uint32_t cv[8] = {
                    stage_constant + GAMMA*(uint32_t)(i+0u), stage_constant + GAMMA*(uint32_t)(i+1u),
                    stage_constant + GAMMA*(uint32_t)(i+2u), stage_constant + GAMMA*(uint32_t)(i+3u),
                    stage_constant + GAMMA*(uint32_t)(i+4u), stage_constant + GAMMA*(uint32_t)(i+5u),
                    stage_constant + GAMMA*(uint32_t)(i+6u), stage_constant + GAMMA*(uint32_t)(i+7u)};
                const uint32_t ev[8] = {cv[0]+pair_delta,cv[1]+pair_delta,cv[2]+pair_delta,cv[3]+pair_delta,
                                        cv[4]+pair_delta,cv[5]+pair_delta,cv[6]+pair_delta,cv[7]+pair_delta};
                const __m256i c = _mm256_loadu_si256((const __m256i *)(const void *)cv);
                const __m256i e = _mm256_loadu_si256((const __m256i *)(const void *)ev);
                const __m256i a1 = cell_vector(a, b, c);
                const __m256i b1 = cell_vector(b, a1, e);
                _mm256_storeu_si256((__m256i *)(void *)(s+i), a1);
                _mm256_storeu_si256((__m256i *)(void *)(s+j), b1);
            }
        }
    } else {
#if MUTAVEX_PACKED_SMALL_DIMENSIONS
        for (size_t base = 0u; base < n; base += 16u) {
            permute_small_group_avx2(s, base, stage_constant, dimension);
        }
#else
        const uint32_t partner[8] = {
            (uint32_t)(0u ^ (1u << dimension)), (uint32_t)(1u ^ (1u << dimension)),
            (uint32_t)(2u ^ (1u << dimension)), (uint32_t)(3u ^ (1u << dimension)),
            (uint32_t)(4u ^ (1u << dimension)), (uint32_t)(5u ^ (1u << dimension)),
            (uint32_t)(6u ^ (1u << dimension)), (uint32_t)(7u ^ (1u << dimension))};
        const __m256i perm = _mm256_loadu_si256((const __m256i *)(const void *)partner);
        const uint32_t lower_bits[8] = {
            ((0u & (uint32_t)m) == 0u) ? UINT32_MAX : 0u,
            ((1u & (uint32_t)m) == 0u) ? UINT32_MAX : 0u,
            ((2u & (uint32_t)m) == 0u) ? UINT32_MAX : 0u,
            ((3u & (uint32_t)m) == 0u) ? UINT32_MAX : 0u,
            ((4u & (uint32_t)m) == 0u) ? UINT32_MAX : 0u,
            ((5u & (uint32_t)m) == 0u) ? UINT32_MAX : 0u,
            ((6u & (uint32_t)m) == 0u) ? UINT32_MAX : 0u,
            ((7u & (uint32_t)m) == 0u) ? UINT32_MAX : 0u};
        const __m256i lower_mask = _mm256_loadu_si256((const __m256i *)(const void *)lower_bits);
        const __m256i upper_mask = _mm256_xor_si256(lower_mask, _mm256_set1_epi32(-1));
        for (size_t base = 0; base < n; base += 8u) {
            uint32_t cv[8], ev[8];
            for (size_t lane = 0; lane < 8u; ++lane) {
                cv[lane] = stage_constant + GAMMA * (uint32_t)(base + lane);
                ev[lane] = cv[lane];
            }
            const __m256i c = _mm256_loadu_si256((const __m256i *)(const void *)cv);
            const __m256i e = _mm256_loadu_si256((const __m256i *)(const void *)ev);
            const __m256i x = _mm256_loadu_si256((const __m256i *)(const void *)(s + base));
            const __m256i partner_x = _mm256_permutevar8x32_epi32(x, perm);
            const __m256i a1all = cell_vector(x, partner_x, c);
            const __m256i after_a = _mm256_blendv_epi8(x, a1all, lower_mask);
            const __m256i updated_low_partner = _mm256_permutevar8x32_epi32(after_a, perm);
            const __m256i b1all = cell_vector(x, updated_low_partner, e);
            const __m256i result = _mm256_blendv_epi8(after_a, b1all, upper_mask);
            _mm256_storeu_si256((__m256i *)(void *)(s + base), result);
        }
#endif
    }
}
#endif

#if MUTAVEX_DIRECT_PAIR_TRAVERSAL && !MUTAVEX_USE_AVX2
#define DEFINE_SCALAR_PERMUTATION(NAME, WORDS, DEPTH) \
    static void NAME(uint32_t *s, uint32_t domain) { \
        for (unsigned stage = 0; stage < 2u * (DEPTH); ++stage) { \
            const unsigned dim = permutation_dimension(stage, (DEPTH), domain); \
            permute_stage_scalar(s, (WORDS), domain, stage, dim); \
        } \
    }
DEFINE_SCALAR_PERMUTATION(permute_scalar_16, 16u, 4u)
DEFINE_SCALAR_PERMUTATION(permute_scalar_32, 32u, 5u)
DEFINE_SCALAR_PERMUTATION(permute_scalar_64, 64u, 6u)
DEFINE_SCALAR_PERMUTATION(permute_scalar_128, 128u, 7u)
#undef DEFINE_SCALAR_PERMUTATION
#elif MUTAVEX_USE_AVX2
#define DEFINE_AVX2_PERMUTATION(NAME, WORDS, DEPTH) \
    static void NAME(uint32_t *s, uint32_t domain) { \
        for (unsigned stage = 0; stage < 2u * (DEPTH); ++stage) { \
            const unsigned dim = permutation_dimension(stage, (DEPTH), domain); \
            permute_stage_avx2(s, (WORDS), domain, stage, dim); \
        } \
    }
DEFINE_AVX2_PERMUTATION(permute_avx2_16, 16u, 4u)
DEFINE_AVX2_PERMUTATION(permute_avx2_32, 32u, 5u)
DEFINE_AVX2_PERMUTATION(permute_avx2_64, 64u, 6u)
DEFINE_AVX2_PERMUTATION(permute_avx2_128, 128u, 7u)
#undef DEFINE_AVX2_PERMUTATION
#endif

static void permute(uint32_t *s, size_t n, uint32_t domain)
{
#if MUTAVEX_DIRECT_PAIR_TRAVERSAL
    switch (n) {
#if MUTAVEX_USE_AVX2
    case 16u: permute_avx2_16(s, domain); return;
    case 32u: permute_avx2_32(s, domain); return;
    case 64u: permute_avx2_64(s, domain); return;
    case 128u: permute_avx2_128(s, domain); return;
#else
    case 16u: permute_scalar_16(s, domain); return;
    case 32u: permute_scalar_32(s, domain); return;
    case 64u: permute_scalar_64(s, domain); return;
    case 128u: permute_scalar_128(s, domain); return;
#endif
    default: break;
    }
#endif
    const unsigned depth = log2_words(n);
    for (unsigned stage = 0; stage < 2u * depth; ++stage) {
        const unsigned dim = permutation_dimension(stage, depth, domain);
#if MUTAVEX_USE_AVX2
        permute_stage_avx2(s, n, domain, stage, dim);
#elif MUTAVEX_DIRECT_PAIR_TRAVERSAL
        permute_stage_scalar(s, n, domain, stage, dim);
#else
        const size_t mask = (size_t)1u << dim;
        for (size_t i = 0; i < n; ++i) {
            if ((i & mask) != 0u) continue;
            const size_t j = i | mask;
            const uint32_t c = domain + GAMMA * (uint32_t)(1u + n * stage + i);
            const uint32_t e = domain + GAMMA * (uint32_t)(1u + n * stage + j);
            s[i] = cell(s[i], s[j], c);
            s[j] = cell(s[j], s[i], e);
        }
#endif
    }
}

#if !MUTAVEX_DIRECT_PAIR_TRAVERSAL
static void output_block(const uint32_t *state, uint32_t *z, size_t n, uint64_t index,
                         uint8_t *out, size_t take)
{
    if (z != state) memcpy(z, state, n * sizeof(uint32_t));
    z[n - 2u] ^= (uint32_t)index;
    z[n - 1u] ^= (uint32_t)(index >> 32);
    permute(z, n, UINT32_C(0x4F555450));
    size_t written = 0u;
    for (size_t i = 0u; i < 8u && written < take; ++i) {
        const size_t count = take - written < 4u ? take - written : 4u;
        store_le32_prefix(out + written, z[i], count);
        written += count;
    }
}
#endif

#if MUTAVEX_DIRECT_PAIR_TRAVERSAL
static void output_block_prefix(uint32_t *z, size_t n, uint64_t index,
                                uint8_t *out, size_t take, int prepared)
{
    const size_t words = (take + 3u) / 4u;
    z[n - 2u] ^= (uint32_t)index;
    z[n - 1u] ^= (uint32_t)(index >> 32);
#if MUTAVEX_USE_AVX2
    permute_out_pruned_avx2(z, n, words, prepared);
#else
    permute_out_pruned_scalar(z, n, words, prepared);
#endif
    size_t written = 0u;
    for (size_t i = 0u; i < words; ++i) {
        const size_t count = take - written < 4u ? take - written : 4u;
        store_le32_prefix(out + written, z[i], count);
        written += count;
    }
}
#endif

static MUTAVEX_NOINLINE bool derive_output_blocks(uint32_t *state, size_t n,
                                                  uint8_t *output,
                                                  size_t output_len, int prepared)
{
    size_t produced = 0u;
    uint64_t index = 0u;
#if !MUTAVEX_DIRECT_PAIR_TRAVERSAL
    (void)prepared;
#endif
#if MUTAVEX_DIRECT_PAIR_TRAVERSAL
    uint32_t z[MAX_WORDS];
    int z_used = 0;
    while (produced < output_len) {
#if MUTAVEX_USE_AVX2
        if (output_len - produced >= 256u && index <= UINT64_MAX - UINT64_C(7)) {
            output_batch8_avx2(state, n, index, output + produced,
                               output_len - produced, prepared);
            produced += 256u;
            index += UINT64_C(8);
            continue;
        }
#endif
        const size_t take = output_len - produced < 32u ? output_len - produced : 32u;
        memcpy(z, state, n * sizeof(uint32_t));
        z_used = 1;
        output_block_prefix(z, n, index, output + produced, take, prepared);
        produced += take;
        if (produced < output_len) {
            if (index == UINT64_MAX) {
                if (z_used) secure_zero_state(z, n);
                return false;
            }
            ++index;
        }
    }
#else
    uint32_t z[MAX_WORDS];
    int z_used = 0;
    while (produced < output_len) {
        const size_t take = output_len - produced < 32u ? output_len - produced : 32u;
        output_block(state, z, n, index, output + produced, take);
        z_used = 1;
        produced += take;
        if (produced < output_len) {
            if (index == UINT64_MAX) {
                if (z_used) secure_zero_state(z, n);
                return false;
            }
            ++index;
        }
    }
#endif
    if (z_used) secure_zero_state(z, n);
    return true;
}

bool mutavex_derive(const uint8_t *key, size_t key_len,
                    const uint8_t *context, size_t context_len,
                    uint8_t *output, size_t output_len)
{
    if (key == NULL || (context == NULL && context_len != 0u) ||
        (output == NULL && output_len != 0u) ||
        (context_len > UINT32_MAX) ||
        !(key_len == 16u || key_len == 32u || key_len == 64u ||
          key_len == 128u || key_len == 256u)) return false;
    if (output_len == 0u) return true;

    const size_t kwords = key_len / 4u;
    const size_t n = kwords < 8u ? 16u : 2u * kwords;
    uint32_t s[MAX_WORDS];
    for (size_t i = 0; i < n; ++i) s[i] = GAMMA * (uint32_t)(i + 1u);
    for (size_t i = 0; i < kwords; ++i) s[i] ^= load_le32(key + 4u * i);
    s[n - 1u] ^= (uint32_t)key_len;
    s[n - 2u] ^= (uint32_t)context_len;
    permute(s, n, UINT32_C(0x494E4954));

    size_t offset = 0;
    while (context_len - offset >= 32u) {
        for (size_t i = 0; i < 8u; ++i) s[i] ^= load_le32(context + offset + 4u * i);
        permute(s, n, UINT32_C(0x44415441));
        offset += 32u;
    }
    {
        const size_t rem = context_len - offset;
        const size_t complete_words = rem / 4u;
        const size_t tail_bytes = rem & 3u;
        for (size_t i = 0u; i < complete_words; ++i)
            s[i] ^= load_le32(context + offset + 4u * i);
        uint32_t final_word = UINT32_C(0x80) << (unsigned)(8u * tail_bytes);
        for (size_t j = 0u; j < tail_bytes; ++j)
            final_word |= (uint32_t)context[offset + 4u * complete_words + j]
                          << (unsigned)(8u * j);
        s[complete_words] ^= final_word;
    }
    permute(s, n, UINT32_C(0x46494E4C));

#if MUTAVEX_DIRECT_PAIR_TRAVERSAL
    int prepared = 0;
#if MUTAVEX_OUTPUT_PRECOMPUTATION
    if (output_len >= 136u) {
#if MUTAVEX_USE_AVX2
        precompute_out_avx2(s, n);
#else
        precompute_out_scalar(s, n);
#endif
        prepared = 1;
    }
#endif
    if (output_len <= 32u) {
        output_block_prefix(s, n, 0u, output, output_len, prepared);
        secure_zero_state(s, n);
        return true;
    }
    const bool output_ok = derive_output_blocks(s, n, output, output_len, prepared);
#else
    if (output_len <= 32u) {
        output_block(s, s, n, 0u, output, output_len);
        secure_zero_state(s, n);
        return true;
    }
    const bool output_ok = derive_output_blocks(s, n, output, output_len, 0);
#endif
    secure_zero_state(s, n);
    return output_ok;
}

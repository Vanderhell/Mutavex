#define _POSIX_C_SOURCE 200809L
#include <openssl/evp.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#ifdef _WIN32
#include <windows.h>
#endif

extern _Bool mutavex_derive(const uint8_t *, size_t,
    const uint8_t *, size_t, uint8_t *, size_t);
extern int parallel8_scalar_batch(const uint8_t *, size_t,
    const uint8_t *const [8], size_t, uint8_t *const [8], size_t);
extern int parallel8_avx2_batch(const uint8_t *, size_t,
    const uint8_t *const [8], size_t, uint8_t *const [8], size_t);

#ifndef MUTAVEX_BENCH_COMPILER
#define MUTAVEX_BENCH_COMPILER "unknown"
#define MUTAVEX_BENCH_VERSION "unknown"
#define MUTAVEX_BENCH_OPTIMIZATION "unknown"
#endif

static volatile uint8_t sink;

static uint64_t now_ns(void)
{
#ifdef _WIN32
    LARGE_INTEGER frequency, value;
    QueryPerformanceFrequency(&frequency);
    QueryPerformanceCounter(&value);
    return (uint64_t)(value.QuadPart * INT64_C(1000000000) / frequency.QuadPart);
#else
    struct timespec value;
    if (clock_gettime(CLOCK_MONOTONIC, &value) != 0) return 0u;
    return (uint64_t)value.tv_sec * UINT64_C(1000000000) + (uint64_t)value.tv_nsec;
#endif
}

static int shake_one(EVP_MD_CTX *ctx, const uint8_t *key, size_t key_len,
                     const uint8_t *context, size_t context_len,
                     uint8_t *output, size_t output_len)
{
    static const uint8_t tag[] = "MUTAVEX-BENCH-V1";
    const uint8_t key_size[4] = {(uint8_t)key_len, (uint8_t)(key_len >> 8),
        (uint8_t)(key_len >> 16), (uint8_t)(key_len >> 24)};
    const uint8_t context_size[4] = {(uint8_t)context_len,
        (uint8_t)(context_len >> 8), (uint8_t)(context_len >> 16),
        (uint8_t)(context_len >> 24)};
    return EVP_MD_CTX_reset(ctx) == 1 &&
        EVP_DigestInit_ex(ctx, EVP_shake256(), NULL) == 1 &&
        EVP_DigestUpdate(ctx, tag, sizeof(tag) - 1u) == 1 &&
        EVP_DigestUpdate(ctx, key_size, sizeof(key_size)) == 1 &&
        EVP_DigestUpdate(ctx, key, key_len) == 1 &&
        EVP_DigestUpdate(ctx, context_size, sizeof(context_size)) == 1 &&
        EVP_DigestUpdate(ctx, context, context_len) == 1 &&
        EVP_DigestFinalXOF(ctx, output, output_len) == 1;
}

static int execute(unsigned implementation, EVP_MD_CTX *shake,
                   const uint8_t *key, size_t key_len,
                   const uint8_t *contexts[8], size_t context_len,
                   uint8_t *outputs[8], size_t output_len)
{
    if (implementation == 0u) {
        for (size_t lane = 0u; lane < 8u; ++lane)
            if (!mutavex_derive(key, key_len, contexts[lane],
                    context_len, outputs[lane], output_len)) return 0;
        return 1;
    }
    if (implementation == 1u)
        return parallel8_scalar_batch(key, key_len, contexts, context_len,
                                   outputs, output_len);
    if (implementation == 2u)
        return parallel8_avx2_batch(key, key_len, contexts, context_len,
                                 outputs, output_len);
    for (size_t lane = 0u; lane < 8u; ++lane)
        if (!shake_one(shake, key, key_len, contexts[lane], context_len,
                       outputs[lane], output_len)) return 0;
    return 1;
}

int main(int argc, char **argv)
{
    static const size_t key_lengths[] = {16u, 32u, 64u, 128u, 256u};
    static const size_t context_lengths[] = {8u, 24u, 32u, 64u};
    static const size_t output_lengths[] = {1u, 4u, 8u, 16u, 24u, 32u};
    static const char *names[] = {"sequential_public_avx2",
        "shared_initialization_scalar_batch8", "shared_initialization_avx2_batch8",
        "shake256_evp_sequential_batch_batch8"};
    if (argc != 2) return 2;
    FILE *file = NULL;
#ifdef _MSC_VER
    if (fopen_s(&file, argv[1], "w") != 0) file = NULL;
#else
    file = fopen(argv[1], "w");
#endif
    if (file == NULL) return 2;
    EVP_MD_CTX *shake = EVP_MD_CTX_new();
    if (shake == NULL) { fclose(file); return 2; }
    fputs("implementation,key_bytes,context_bytes,output_bytes,sample_index,iterations,elapsed_ns,batch_ns,amortized_ns_per_derivation,derivations_per_second,speedup_vs_public_derivation,compiler,compiler_version,optimization\n", file);

    uint8_t key[256], contexts_storage[8][64], outputs_storage[8][32];
    const uint8_t *contexts[8];
    uint8_t *outputs[8];
    for (size_t lane = 0u; lane < 8u; ++lane) {
        contexts[lane] = contexts_storage[lane];
        outputs[lane] = outputs_storage[lane];
    }
    for (size_t ki = 0u; ki < sizeof(key_lengths)/sizeof(key_lengths[0]); ++ki) {
        for (size_t ci = 0u; ci < sizeof(context_lengths)/sizeof(context_lengths[0]); ++ci) {
            for (size_t oi = 0u; oi < sizeof(output_lengths)/sizeof(output_lengths[0]); ++oi) {
                const size_t key_len = key_lengths[ki];
                const size_t context_len = context_lengths[ci];
                const size_t output_len = output_lengths[oi];
                for (size_t i = 0u; i < key_len; ++i)
                    key[i] = (uint8_t)(i * 73u + key_len * 11u + 0xA5u);
                for (size_t lane = 0u; lane < 8u; ++lane) {
                    for (size_t i = 0u; i < context_len; ++i)
                        contexts_storage[lane][i] = (uint8_t)(i * 61u +
                            context_len * 7u + lane * 29u + 0x37u);
                    if (context_len > 3u) contexts_storage[lane][(lane + 3u) % context_len] = 0u;
                }
                uint8_t expected[8][32];
                if (!execute(0u, shake, key, key_len, contexts, context_len,
                             outputs, output_len)) return 3;
                memcpy(expected, outputs_storage, sizeof(expected));
                for (unsigned implementation = 1u; implementation < 4u; ++implementation) {
                    if (!execute(implementation, shake, key, key_len, contexts,
                                 context_len, outputs, output_len)) return 3;
                    if (implementation < 3u) {
                        for (size_t lane = 0u; lane < 8u; ++lane)
                            if (memcmp(expected[lane], outputs_storage[lane], output_len) != 0)
                                return 4;
                    } else {
                        uint8_t shake_repeat[8][32];
                        uint8_t *repeat_ptrs[8];
                        for (size_t lane = 0u; lane < 8u; ++lane) repeat_ptrs[lane] = shake_repeat[lane];
                        if (!execute(implementation, shake, key, key_len, contexts,
                                     context_len, repeat_ptrs, output_len)) return 3;
                        for (size_t lane = 0u; lane < 8u; ++lane)
                            if (memcmp(outputs_storage[lane], shake_repeat[lane], output_len) != 0)
                                return 4;
                    }
                }
                double samples[4][7];
                const unsigned iterations = 100u;
                for (unsigned sample = 0u; sample < 7u; ++sample) {
                    for (unsigned order = 0u; order < 4u; ++order) {
                        const unsigned implementation = (sample + order) % 4u;
                        const uint64_t start = now_ns();
                        for (unsigned iteration = 0u; iteration < iterations; ++iteration) {
                            if (!execute(implementation, shake, key, key_len, contexts,
                                         context_len, outputs, output_len)) return 5;
                            sink ^= outputs_storage[(iteration + sample) & 7u]
                                [(iteration + sample) % output_len];
                        }
                        const uint64_t elapsed = now_ns() - start;
                        samples[implementation][sample] = (double)elapsed / iterations;
                    }
                }
                for (unsigned implementation = 0u; implementation < 4u; ++implementation) {
                    for (unsigned sample = 0u; sample < 7u; ++sample) {
                        const double batch_ns = samples[implementation][sample];
                        const double baseline_ns = samples[0][sample];
                        fprintf(file, "%s,%zu,%zu,%zu,%u,%u,%.0f,%.3f,%.3f,%.3f,%.6f,%s,%s,\"%s\"\n",
                            names[implementation], key_len, context_len, output_len,
                            sample, iterations, batch_ns * iterations, batch_ns,
                            batch_ns / 8.0, 8.0e9 / batch_ns,
                            baseline_ns / batch_ns, MUTAVEX_BENCH_COMPILER,
                            MUTAVEX_BENCH_VERSION, MUTAVEX_BENCH_OPTIMIZATION);
                    }
                }
            }
        }
    }
    fclose(file);
    EVP_MD_CTX_free(shake);
    fprintf(stderr, "PARALLEL_FIXED_BENCH samples=%u sink=%u\n", 5u*4u*6u*4u*7u,
            (unsigned)sink);
    return 0;
}

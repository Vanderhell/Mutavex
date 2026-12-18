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
extern int parallel8_avx2_batch(const uint8_t *, size_t,
    const uint8_t *const [8], size_t, uint8_t *const [8], size_t);
extern int flexible_avx2_batch(const uint8_t *, size_t,
    const uint8_t *const [8], size_t, uint8_t *const [8], const size_t [8], size_t);

#ifndef MUTAVEX_BENCH_COMPILER
#define MUTAVEX_BENCH_COMPILER "unknown"
#define MUTAVEX_BENCH_VERSION "unknown"
#define MUTAVEX_BENCH_OPTIMIZATION "unknown"
#endif

enum { IMPL_SEQUENTIAL = 0, IMPL_FIXED_PARALLEL = 1, IMPL_FLEXIBLE_PARALLEL = 2, IMPL_SHAKE = 3 };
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
                   const uint8_t *const contexts[8], size_t context_len,
                   uint8_t *outputs[8], const size_t lengths[8], size_t active)
{
    if (implementation == IMPL_SEQUENTIAL) {
        for (size_t lane = 0u; lane < active; ++lane)
            if (!mutavex_derive(key, key_len, contexts[lane],
                    context_len, outputs[lane], lengths[lane])) return 0;
        return 1;
    }
    if (implementation == IMPL_FIXED_PARALLEL) {
        for (size_t lane = 1u; lane < 8u; ++lane)
            if (lengths[lane] != lengths[0]) return 0;
        return parallel8_avx2_batch(key, key_len, contexts, context_len,
                                 outputs, lengths[0]);
    }
    if (implementation == IMPL_FLEXIBLE_PARALLEL)
        return flexible_avx2_batch(key, key_len, contexts, context_len,
                                 outputs, lengths, active);
    for (size_t lane = 0u; lane < active; ++lane)
        if (!shake_one(shake, key, key_len, contexts[lane], context_len,
                       outputs[lane], lengths[lane])) return 0;
    return 1;
}

static const char *implementation_name(unsigned implementation)
{
    static const char *names[] = {"sequential_public_derivation", "fixed_avx2_batch8",
        "flexible_avx2_batch", "shake256_evp_sequential_batch"};
    return names[implementation];
}

int main(int argc, char **argv)
{
    static const size_t key_lengths[] = {16u, 32u, 64u, 128u, 256u};
    static const size_t context_lengths[] = {8u, 24u, 32u, 64u};
    static const size_t uniform_lengths[] = {1u, 32u, 136u};
    static const size_t mixed_lengths[] = {1u, 4u, 8u, 16u, 24u, 32u, 72u, 136u};
    static const char *case_names[] = {"uniform_1", "uniform_32", "uniform_136", "mixed_prefix"};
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
    fputs("implementation,batch_size,key_bytes,context_bytes,output_case,output_lengths,sample_index,iterations,elapsed_ns,batch_ns,amortized_ns_per_derivation,derivations_per_second,speedup_vs_sequential,compiler,compiler_version,optimization\n", file);

    uint8_t key[256], contexts_storage[8][64], outputs_storage[8][136];
    uint8_t expected[8][136], shake_repeat[8][136];
    const uint8_t *contexts[8];
    uint8_t *outputs[8], *repeat_outputs[8];
    for (size_t lane = 0u; lane < 8u; ++lane) {
        contexts[lane] = contexts_storage[lane];
        outputs[lane] = outputs_storage[lane];
        repeat_outputs[lane] = shake_repeat[lane];
    }

    unsigned total_samples = 0u;
    for (size_t ki = 0u; ki < sizeof(key_lengths)/sizeof(key_lengths[0]); ++ki) {
        const size_t key_len = key_lengths[ki];
        for (size_t ci = 0u; ci < sizeof(context_lengths)/sizeof(context_lengths[0]); ++ci) {
            const size_t context_len = context_lengths[ci];
            for (size_t lane = 0u; lane < key_len; ++lane)
                key[lane] = (uint8_t)(lane * 73u + key_len * 11u + 0xA5u);
            for (size_t lane = 0u; lane < 8u; ++lane) {
                for (size_t i = 0u; i < context_len; ++i)
                    contexts_storage[lane][i] = (uint8_t)(i * 61u +
                        context_len * 7u + lane * 29u + 0x37u);
                if (context_len > 3u) contexts_storage[lane][(lane + 3u) % context_len] = 0u;
            }
            for (size_t batch = 1u; batch <= 8u; ++batch) {
                for (size_t case_index = 0u; case_index < 4u; ++case_index) {
                    size_t lengths[8] = {0u};
                    char length_text[64];
                    if (case_index < 3u) {
                        for (size_t lane = 0u; lane < batch; ++lane)
                            lengths[lane] = uniform_lengths[case_index];
                        (void)snprintf(length_text, sizeof(length_text), "uniform:%zu",
                                       uniform_lengths[case_index]);
                    } else {
                        for (size_t lane = 0u; lane < batch; ++lane)
                            lengths[lane] = mixed_lengths[lane];
                        (void)snprintf(length_text, sizeof(length_text), "mixed:");
                        size_t position = strlen(length_text);
                        for (size_t lane = 0u; lane < batch && position + 5u < sizeof(length_text); ++lane)
                            position += (size_t)snprintf(length_text + position,
                                sizeof(length_text) - position, "%s%zu", lane ? "+" : "",
                                lengths[lane]);
                    }
                    for (size_t lane = batch; lane < 8u; ++lane) {
                        contexts[lane] = NULL;
                        outputs[lane] = NULL;
                        repeat_outputs[lane] = NULL;
                    }
                    for (size_t lane = 0u; lane < batch; ++lane) {
                        contexts[lane] = contexts_storage[lane];
                        outputs[lane] = outputs_storage[lane];
                        repeat_outputs[lane] = shake_repeat[lane];
                    }

                    if (!execute(IMPL_SEQUENTIAL, shake, key, key_len, contexts,
                                 context_len, outputs, lengths, batch)) return 3;
                    for (size_t lane = 0u; lane < batch; ++lane)
                        memcpy(expected[lane], outputs_storage[lane], lengths[lane]);
                    const int fixed_parallel_applicable = batch == 8u && case_index < 2u;
                    const unsigned methods[4] = {IMPL_SEQUENTIAL, IMPL_FIXED_PARALLEL,
                        IMPL_FLEXIBLE_PARALLEL, IMPL_SHAKE};
                    unsigned method_count = 0u, selected[4];
                    for (size_t mi = 0u; mi < 4u; ++mi) {
                        if (methods[mi] == IMPL_FIXED_PARALLEL && !fixed_parallel_applicable) continue;
                        selected[method_count++] = methods[mi];
                    }
                    for (unsigned mi = 1u; mi < method_count; ++mi) {
                        const unsigned implementation = selected[mi];
                        if (!execute(implementation, shake, key, key_len, contexts,
                                     context_len, outputs, lengths, batch)) return 4;
                        if (implementation != IMPL_SHAKE) {
                            for (size_t lane = 0u; lane < batch; ++lane)
                                if (memcmp(expected[lane], outputs_storage[lane], lengths[lane]) != 0)
                                    return 5;
                        } else {
                            if (!execute(implementation, shake, key, key_len, contexts,
                                         context_len, repeat_outputs, lengths, batch)) return 6;
                            for (size_t lane = 0u; lane < batch; ++lane)
                                if (memcmp(outputs_storage[lane], shake_repeat[lane], lengths[lane]) != 0)
                                    return 7;
                        }
                    }

                    uint8_t warmup_outputs[8][136];
                    uint8_t *warmup_ptrs[8];
                    for (size_t lane = 0u; lane < 8u; ++lane) warmup_ptrs[lane] = warmup_outputs[lane];
                    for (unsigned mi = 0u; mi < method_count; ++mi)
                        for (unsigned warm = 0u; warm < 3u; ++warm)
                            if (!execute(selected[mi], shake, key, key_len, contexts,
                                         context_len, warmup_ptrs, lengths, batch)) return 8;

                    double samples[4][7] = {{0.0}};
                    const unsigned iterations = 50u;
                    for (unsigned sample = 0u; sample < 7u; ++sample) {
                        for (unsigned order = 0u; order < method_count; ++order) {
                            const unsigned implementation = selected[(sample + order) % method_count];
                            const uint64_t start = now_ns();
                            for (unsigned iteration = 0u; iteration < iterations; ++iteration) {
                                if (!execute(implementation, shake, key, key_len, contexts,
                                             context_len, outputs, lengths, batch)) return 9;
                                const size_t lane = (iteration + sample) % batch;
                                const size_t byte_index = (iteration + sample) % lengths[lane];
                                sink ^= outputs_storage[lane][byte_index];
                            }
                            const uint64_t elapsed = now_ns() - start;
                            samples[implementation][sample] = (double)elapsed / iterations;
                        }
                    }
                    for (unsigned mi = 0u; mi < method_count; ++mi) {
                        const unsigned implementation = selected[mi];
                        for (unsigned sample = 0u; sample < 7u; ++sample) {
                            const double batch_ns = samples[implementation][sample];
                            const double baseline_ns = samples[IMPL_SEQUENTIAL][sample];
                            fprintf(file, "%s,%zu,%zu,%zu,%s,\"%s\",%u,%u,%.0f,%.3f,%.3f,%.3f,%.6f,%s,%s,\"%s\"\n",
                                implementation_name(implementation), batch, key_len,
                                context_len, case_names[case_index], length_text, sample,
                                iterations, batch_ns * iterations, batch_ns,
                                (double)batch_ns / (double)batch,
                                (double)batch * 1.0e9 / batch_ns, baseline_ns / batch_ns,
                                MUTAVEX_BENCH_COMPILER, MUTAVEX_BENCH_VERSION,
                                MUTAVEX_BENCH_OPTIMIZATION);
                            ++total_samples;
                        }
                    }
                }
            }
        }
    }
    fclose(file);
    EVP_MD_CTX_free(shake);
    fprintf(stderr, "PARALLEL_FLEXIBLE_BENCH samples=%u sink=%u\n", total_samples, (unsigned)sink);
    return 0;
}

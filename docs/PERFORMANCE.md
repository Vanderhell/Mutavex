# Performance and memory measurements

All figures are measurements of this implementation, not general performance guarantees. Mutavex and SHAKE256 are compared for runtime only; no security equivalence is implied.

## Single derivation

The current campaign used GCC 13.3.0 Release (`-O3 -DNDEBUG`) on an AMD Ryzen 7 7730U with Radeon Graphics, Ubuntu 24.04 under WSL2 (kernel 5.15.167.4). The AVX2 backend was explicitly compiled with `-mavx2`. OpenSSL 3.0.13 EVP SHAKE256 used the same `MUTAVEX-BENCH-V1 || LE32(key_len) || key || LE32(context_len) || context` input framing, requested output size, and per-call reset, initialization, absorption, finalization and extraction. Timing used a monotonic clock, warm-up, and seven repetitions per group. Values below use 8-byte context and median latency; the 4096-byte values are throughput in MiB/s.

| Key bytes | Scalar 1 B (µs) | AVX2 1 B (µs) | SHAKE 1 B (µs) | Scalar 136 B (µs) | AVX2 136 B (µs) | SHAKE 136 B (µs) | Scalar 4096 B (MiB/s) | AVX2 4096 B (MiB/s) | SHAKE 4096 B (MiB/s) |
|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 16 | 0.597 | 0.387 | 0.534 | 1.339 | 1.102 | 0.540 | 173.4 | 906.5 | 544.4 |
| 32 | 0.593 | 0.386 | 0.533 | 1.337 | 1.091 | 0.540 | 174.1 | 900.1 | 545.1 |
| 64 | 1.345 | 0.799 | 0.533 | 2.731 | 2.013 | 0.543 | 92.4 | 451.4 | 545.5 |
| 128 | 3.098 | 1.700 | 0.755 | 5.736 | 3.869 | 0.763 | 47.2 | 225.2 | 527.2 |
| 256 | 7.173 | 3.983 | 0.973 | 12.334 | 7.790 | 0.979 | 23.8 | 111.2 | 511.5 |

Mutavex uses more time than this SHAKE256 setup for the larger key profiles in these short-output groups. AVX2 increases long-output throughput on the small profiles; for the larger profiles, SHAKE256 EVP has higher measured throughput. These results are specific to this machine and benchmark setup.

For the 64-byte context, the same measurements were:

| Key bytes | Scalar 1 B (µs) | AVX2 1 B (µs) | SHAKE 1 B (µs) | Scalar 136 B (µs) | AVX2 136 B (µs) | SHAKE 136 B (µs) | Scalar 4096 B (MiB/s) | AVX2 4096 B (MiB/s) | SHAKE 4096 B (MiB/s) |
|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 16 | 1.027 | 0.640 | 0.531 | 1.774 | 1.361 | 0.542 | 170.0 | 854.1 | 544.8 |
| 32 | 1.027 | 0.633 | 0.532 | 1.781 | 1.350 | 0.543 | 170.9 | 854.5 | 544.8 |
| 64 | 2.364 | 1.358 | 0.754 | 3.757 | 2.541 | 0.760 | 90.3 | 423.9 | 528.6 |
| 128 | 5.450 | 2.906 | 0.755 | 8.097 | 5.057 | 0.766 | 45.9 | 210.7 | 527.3 |
| 256 | 12.696 | 6.852 | 0.973 | 17.817 | 10.652 | 0.980 | 23.0 | 102.7 | 511.4 |

## Experimental parallel derivation

Parallel derivation is verification/benchmark-only and is not part of the public API. The retained campaigns use a common key and context length, process independent contexts in lanes, and compare every result with sequential public derivations. The SHAKE comparator performs sequential EVP calls. Seven repetitions were made for matched groups. Current project-built reruns used the hardware/compiler above, GCC 13.3.0 Release, `-O3 -DNDEBUG`, and AVX2 `-mavx2`; CSV files contain raw samples.

The fixed eight-lane AVX2 path had a median 3.48x batch speedup over eight sequential AVX2 public calls across 120 groups (group range 2.85x–4.19x). The flexible AVX2 path's median speedup over sequential calls by batch size was: 1 lane 1.00x, 2 lanes 1.00x, 3 lanes 1.23x, 4 lanes 1.60x, 5 lanes 1.99x, 6 lanes 2.38x, 7 lanes 2.72x, and 8 lanes 3.09x. Minima and maxima vary by context/output combination; use the raw files for per-case values. Small batches do not consistently benefit.

Recovered earlier parallel CSV artifacts lacked source revision and exact hardware metadata. They remain preserved as historical evidence with provenance explicitly incomplete. The current reruns are separately retained in `parallel_derivation_fixed.csv` and `parallel_derivation_flexible.csv`; summaries are in `parallel_derivation_summary.csv`. Provenance is recorded in `benchmark_provenance.json`.

## Code and stack measurements

The current GCC Release build with `-fstack-usage` reported scalar `.text` 6,218 bytes, `.rodata` 80 bytes, writable data 16 bytes combined, and a 1,328-byte `mutavex_derive` frame; the largest measured path estimate was 1,384 bytes including the nested permutation frame. AVX2 reported `.text` 22,717 bytes, `.rodata` 900 bytes, writable data 16 bytes combined, and a 1,440-byte public derivation frame. Its eight-output helper had a 4,256-byte frame and the largest measured path estimate was 5,696 bytes. Compiler frame reports are build-specific and their call-chain sums are estimates, not universal stack bounds. The 128-word state itself occupies 512 bytes and is not the whole stack requirement.

Raw per-sample performance data is retained in `single_derivation_scalar.csv` and `single_derivation_avx2.csv`. Machine-readable summaries are in `single_derivation_summary.csv`. Reproduce with `MUTAVEX_BUILD_BENCHMARKS=ON`; parallel experiments require `MUTAVEX_BUILD_PARALLEL_BENCHMARKS=ON` and remain optional. OpenSSL is benchmark-only and is not linked by the production library.

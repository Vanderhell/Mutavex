# Performance and memory measurements

All figures are measurements of this implementation, not general performance guarantees. Mutavex and SHAKE256 are compared for runtime only; no security equivalence is implied.

## Secure-clearing recovery measurements

A matched comparison was executed against the pre-hardening source `b86b297658059b6506589f9aadc9f69d9d230c06` and hardened source `6d144aa09c108111f9d460d16d11581f3fe36ec0`, using the current source fingerprint in [`clearing_recovery_provenance.json`](../evidence/clearing_recovery_provenance.json). It used GCC 13.3.0 Release (`-O3 -DNDEBUG -Wall -Wextra -Wpedantic -Wconversion -Wsign-conversion`) on an AMD Ryzen 7 7730U under Ubuntu 24.04/WSL2, with AVX2 `-mavx2`; each source/backend was pinned to logical CPU 1, seven samples per workload, and rotated order over three rounds. The campaign covered five profiles, 8- and 64-byte contexts, and output lengths 1, 16, 32, 64, 136, 256, 1024, and 4096 bytes. It retained 18 raw CSV files and computes per-group medians and ratios in [`clearing_recovery_summary.csv`](../evidence/clearing_recovery_summary.csv).

Unrelated CPU-bound test processes were active on other cores during this measurement window. Package-level power and thermal contention could not be excluded, and measurements varied with run order. These data are therefore retained as diagnostic measurements, not accepted as reliable performance claims or evidence that either the 90% throughput objective or 5% short-output regression objective was met. This comparison does not establish those performance acceptance targets. The current short-output and throughput values must be remeasured on an otherwise idle host before they are presented as representative. Historical tables below remain labeled as pre-hardening measurements.

## Explicit-buffer clearing impact

A matched local GCC 13.3.0 Release comparison was run on the same AMD Ryzen 7 7730U host under Ubuntu 24.04/WSL2, with `-O3 -DNDEBUG` and AVX2 `-mavx2`. The pre-hardening executable used source commit `b86b297658059b6506589f9aadc9f69d9d230c06`; the hardened executable used source commit `cf4ce91921ab0f376c4aa0fa9c883afd7c5663fd`. Both used the same build directory, compiler, flags, benchmark program, seven repetitions, inputs, and workload matrix. Each backend CSV contains 560 Mutavex and 560 SHAKE256 EVP timed rows: five key profiles, 8- and 64-byte contexts, eight output lengths (1, 16, 32, 64, 136, 256, 1024, 4096 bytes), and seven samples. The figures below use only the matching Mutavex implementation rows, taking the median of seven `ns_per_operation` samples for the 8-byte context. The 4096-byte throughput is median MiB/s. Values are baseline → hardened; these paired runs measure the combined source cleanup and explicit-buffer clearing changes and are not historical campaign measurements. Raw CSVs: [scalar baseline](../evidence/buffer-clearing-baseline-scalar.csv), [scalar hardened](../evidence/buffer-clearing-hardened-scalar.csv), [AVX2 baseline](../evidence/buffer-clearing-baseline-avx2.csv), [AVX2 hardened](../evidence/buffer-clearing-hardened-avx2.csv). Full provenance is in [`buffer_clearing_benchmark_provenance.json`](../evidence/buffer_clearing_benchmark_provenance.json).

| Backend | Key bytes | 1-byte latency (ns) | 136-byte latency (ns) | 4096-byte throughput (MiB/s) |
|---|---:|---:|---:|---:|
| Scalar | 16 | 611.9 → 615.3 (+0.6%) | 1384.3 → 1440.7 (+4.1%) | 170.14 → 130.79 (-23.1%) |
| Scalar | 32 | 609.4 → 673.6 (+10.5%) | 1377.4 → 1591.9 (+15.6%) | 169.14 → 142.91 (-15.5%) |
| Scalar | 64 | 1385.3 → 1395.7 (+0.7%) | 2810.1 → 3103.2 (+10.4%) | 89.86 → 78.61 (-12.5%) |
| Scalar | 128 | 3208.2 → 3222.4 (+0.4%) | 5857.1 → 6178.6 (+5.5%) | 45.99 → 42.99 (-6.5%) |
| Scalar | 256 | 7399.8 → 7597.7 (+2.7%) | 12683.2 → 13033.0 (+2.8%) | 23.20 → 21.65 (-6.7%) |
| AVX2 | 16 | 396.5 → 455.9 (+15.0%) | 1140.3 → 1265.1 (+10.9%) | 880.99 → 533.84 (-39.4%) |
| AVX2 | 32 | 395.6 → 443.5 (+12.1%) | 1124.2 → 1266.3 (+12.6%) | 878.82 → 552.46 (-37.1%) |
| AVX2 | 64 | 818.1 → 800.6 (-2.1%) | 2044.5 → 2305.4 (+12.8%) | 440.22 → 254.10 (-42.3%) |
| AVX2 | 128 | 1745.4 → 2122.4 (+21.6%) | 3909.7 → 4808.5 (+23.0%) | 221.21 → 131.32 (-40.6%) |
| AVX2 | 256 | 4072.7 → 4069.0 (-0.1%) | 7951.0 → 8596.1 (+8.1%) | 108.48 → 73.64 (-32.1%) |

These single matched campaigns show measurable throughput regressions for every tested scalar and AVX2 profile at 4096 bytes. They are reported rather than hidden; no claim is made that the clearing overhead is negligible. The raw per-sample records and provenance are now retained in the repository.

## Single derivation

The following tables are the historical pre-hardening campaign for the source state identified in [`benchmark_provenance.json`](../evidence/benchmark_provenance.json); they are retained as historical evidence and do not describe the current hardened implementation. That campaign used GCC 13.3.0 Release (`-O3 -DNDEBUG`) on an AMD Ryzen 7 7730U with Radeon Graphics, Ubuntu 24.04 under WSL2 (kernel 5.15.167.4). The AVX2 backend was explicitly compiled with `-mavx2`. OpenSSL 3.0.13 EVP SHAKE256 used the same `MUTAVEX-BENCH-V1 || LE32(key_len) || key || LE32(context_len) || context` input framing, requested output size, and per-call reset, initialization, absorption, finalization and extraction. Timing used a monotonic clock, warm-up, and seven repetitions per group. Values below use 8-byte context and median latency; the 4096-byte values are throughput in MiB/s.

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

The current source was compiled with GCC 13.3.0 Release, `-O3 -DNDEBUG -Wall -Wextra -Wpedantic -Wconversion -Wsign-conversion -fstack-usage`; AVX2 additionally used `-mavx2`. `size -A` reported scalar `.text` 6,555 bytes, `.rodata` 80 bytes, and writable `.data` + `.bss` 16 bytes. AVX2 reported `.text` 17,211 bytes, `.rodata` 792 bytes, and writable `.data` + `.bss` 16 bytes. GCC's per-function stack reports list scalar `mutavex_derive` 688 bytes and its multi-block helper 624 bytes; AVX2 lists `mutavex_derive` 832 bytes, its multi-block helper 656 bytes, and the eight-output helper 4,288 bytes. Summing frames along the batch call path gives a conservative 5,776-byte estimate before any additional caller/runtime frames. These compiler-reported frames and sums are build-specific, not universal stack bounds. The 128-word state itself occupies 512 bytes and is not the whole stack requirement.

Raw per-sample performance data is retained in `single_derivation_scalar.csv` and `single_derivation_avx2.csv`. Machine-readable summaries are in `single_derivation_summary.csv`. Reproduce with `MUTAVEX_BUILD_BENCHMARKS=ON`; parallel experiments require `MUTAVEX_BUILD_PARALLEL_BENCHMARKS=ON` and remain optional. OpenSSL is benchmark-only and is not linked by the production library.

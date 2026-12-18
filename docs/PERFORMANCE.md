# Performance and memory measurements

All figures are measurements of this implementation, not general performance guarantees. Mutavex and SHAKE256 are compared for runtime only; no security equivalence is implied.

## Explicit-buffer clearing impact

A matched local GCC 13.3.0 Release comparison was run on the same AMD Ryzen 7 7730U host under Ubuntu 24.04/WSL2, with `-O3 -DNDEBUG` and AVX2 `-mavx2`. The pre-hardening executable was built from the immediately preceding `master` source before edits; the hardened executable used the same build directory, compiler, flags, benchmark program, seven repetitions, inputs, and workload matrix. The figures below are medians across the seven `ns_per_operation` samples for 8-byte contexts. 4096-byte throughput is median MiB/s. Values are baseline → hardened, so these rows report the observed cost/benefit of explicit-buffer clearing and accompanying requested cleanup only; they are not historical campaign measurements.

| Backend | Key bytes | 1-byte latency (ns) | 136-byte latency (ns) | 4096-byte throughput (MiB/s) |
|---|---:|---:|---:|---:|
| Scalar | 16 | 583.2 → 595.3 (+2.1%) | 974.2 → 1004.8 (+3.1%) | 345.20 → 302.89 (-12.3%) |
| Scalar | 32 | 586.1 → 673.0 (+14.8%) | 968.7 → 1091.7 (+12.7%) | 342.10 → 300.16 (-12.3%) |
| Scalar | 64 | 1085.3 → 1076.0 (-0.9%) | 1798.2 → 2030.2 (+12.9%) | 295.25 → 287.42 (-2.7%) |
| Scalar | 128 | 1991.6 → 2011.0 (+1.0%) | 3312.9 → 3510.0 (+6.0%) | 272.14 → 257.55 (-5.4%) |
| Scalar | 256 | 4196.2 → 4262.7 (+1.6%) | 6854.6 → 7006.0 (+2.2%) | 252.62 → 255.41 (+1.1%) |
| AVX2 | 16 | 556.2 → 541.3 (-2.7%) | 853.6 → 903.1 (+5.8%) | 671.95 → 531.10 (-21.0%) |
| AVX2 | 32 | 558.9 → 536.3 (-4.0%) | 846.8 → 903.7 (+6.7%) | 671.45 → 537.57 (-19.9%) |
| AVX2 | 64 | 804.8 → 832.0 (+3.4%) | 1415.9 → 1540.2 (+8.8%) | 468.71 → 350.65 (-25.2%) |
| AVX2 | 128 | 1276.2 → 1431.9 (+12.2%) | 2354.7 → 2837.2 (+20.5%) | 355.74 → 303.49 (-14.7%) |
| AVX2 | 256 | 2535.1 → 2526.8 (-0.3%) | 4504.2 → 4746.9 (+5.4%) | 290.99 → 269.67 (-7.3%) |

These are single matched campaigns and show measurable long-output throughput regressions in most profiles, especially AVX2. They are reported rather than hidden; no claim is made that the clearing overhead is negligible. Raw paired measurements were retained outside the repository during the comparison and are not represented as historical project evidence.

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

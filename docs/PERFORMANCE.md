# Performance and memory measurements

Measurements are implementation- and hardware-specific. The single-derivation results below were recorded using GCC 13.3.0 Release on x86_64 Ubuntu 24.04 under WSL2 with an AMD Ryzen 7 7730U. The native SHAKE256 comparator used OpenSSL EVP and equivalent requested output size; this is a timing comparison, not a security comparison.

| Key bytes | AVX2 1-byte latency (µs) | AVX2 136-byte latency (µs) | AVX2 4096-byte throughput (MiB/s) | SHAKE256 4096-byte throughput (MiB/s) |
|---:|---:|---:|---:|---:|
| 16 | 0.391 | 1.151 | 884.8 | 480.0 |
| 32 | 0.392 | 1.140 | 884.9 | 524.7 |
| 64 | 0.804 | 2.060 | 446.0 | 531.1 |
| 128 | 1.767 | 3.970 | 222.2 | 515.2 |
| 256 | 4.081 | 7.983 | 109.0 | 501.3 |

These measurements are the selected direct-serialization path against its frozen reference for context length 8 bytes. The one-byte latency objective of 2x acceleration was not met; recorded speedups ranged 1.28x–1.45x. The optimized path exceeded the reference on these 4096-byte cases, but SHAKE256 was faster for larger key profiles. Results are medians, not service guarantees.

The retained parallel experiments are test-only. Eight fixed-lane derivations measured 3.224x–3.693x batch speedup over eight sequential derivations. Flexible eight-lane mixed outputs measured 2.101x–2.228x. The SHAKE comparator performed eight sequential EVP calls. These recovered CSVs contain no hardware field; the exact historical CPU is unconfirmed. The observed recovery host is reported only as such in the evidence metadata.

Compiler-reported code and maximum call-chain stack figures from recorded builds: the reference scalar path had 2,702 bytes of text and 1,240 bytes of stack; optimized scalar had 6,218 bytes and 1,384 bytes; AVX2 had 14,592 bytes and 5,760 bytes, including a 4,288-byte batch helper. These are build-specific measurements, not source-level bounds. A 128-word state array occupies 512 bytes, but state storage is not the entire stack requirement.

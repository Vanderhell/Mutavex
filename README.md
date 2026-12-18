# Mutavex 0.1.0

Mutavex is a standalone C11 experimental keyed derivation primitive. It maps a supported binary key and an explicit binary context to a caller-selected number of deterministic bytes. Repeated calls with the same inputs are identical, and shorter outputs are exact prefixes of longer outputs.

> Mutavex is an experimental keyed derivation primitive. Its implementation and selected mathematical properties have undergone extensive testing and partial formal verification. Its cryptographic security has not been established. It is not recommended as a replacement for standardized cryptographic primitives in security-critical production systems.

## Inputs and API

Key lengths are 16, 32, 64, 128, or 256 bytes. Context length is 0 through `UINT32_MAX` bytes, subject to addressability. Output length is any representable `size_t` for valid caller storage. Contexts are binary. A NULL context is accepted only for zero context length; a NULL output only for zero output length. Invalid calls return `false` without changing the output. Inputs are read-only, and output must not overlap key or context. The sole production function is `mutavex_derive` in [`include/mutavex.h`](include/mutavex.h).

The construction uses an adaptive 32-bit cell, fixed-size state profiles from 512 to 4096 bits, four domain-separated permutation schedules, complete key injection, 32-byte context absorption with `0x80` final padding, and independently addressed 32-byte output blocks. The full equations are in [the mathematical specification](docs/MATHEMATICAL_SPECIFICATION.md).

## Build, install, and use

The canonical target is `Mutavex::mutavex`. The portable scalar backend is the default. It uses bounded local state and no heap allocation. An explicitly selected `Mutavex::mutavex_avx2` target is available on x86 when both CPU AVX2 and operating-system YMM-state support are verified at configuration. There is no runtime dispatch.

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release
cmake --install build --prefix install
```

A minimal consumer is in [`examples/minimal.c`](examples/minimal.c); build it with `-DMUTAVEX_BUILD_EXAMPLES=ON`. The production library has no OpenSSL or solver dependency. Tests require Python 3.10+ and are enabled with `-DBUILD_TESTING=ON`. Native mathematical analyses are opt-in with `-DMUTAVEX_BUILD_MATHEMATICAL_VERIFICATION=ON`. Solver-backed checks are opt-in with `-DMUTAVEX_BUILD_FORMAL_VERIFICATION=ON`; CMake verifies imports and fails clearly when the requested solvers are absent. Benchmarks are separately enabled with `-DMUTAVEX_BUILD_BENCHMARKS=ON`.

## Verification and performance

The retained evidence includes C/Python byte comparisons, compiler and sanitizer tests, cell/permutation inversion, differential and Walsh measurements, cube/integral experiments, related-key and cross-profile comparisons, arbitrary-state reconstruction, and bounded solver checks. Selected cell properties were UNSAT under Bitwuzla and CryptoMiniSat encodings; an unrestricted composed pair query was UNKNOWN at its 30-second limit. CLAASP/Sage concrete checks passed on the clean snapshot: 64 cell and 64 pair comparisons against the independent reference and native adapter. Additional reduced-stage searches cover every prefix length but leave exact multi-stage linear and differential trail analysis unresolved. These scoped results do not prove full-primitive security. See [verification](docs/VERIFICATION.md) and [security analysis](docs/SECURITY_ANALYSIS.md).

### Independent Tool-Assisted Verification

Mutavex has undergone extensive mathematical and cryptanalytic evaluation using established third-party verification tools: Z3, Bitwuzla, CryptoMiniSat, CLAASP, and SageMath.

Selected mathematical properties have been formally verified across independent solver implementations. Independent mathematical models have also been cross-checked against the native C11 implementation.

The repository includes reproducible verification procedures, numerical evidence, confirmed mathematical identities, structural findings, and documented limitations.

These results establish specific mathematical and implementation properties, but do not constitute a proof of the construction's overall cryptographic security.

Release measurements are hardware-specific. On an AMD Ryzen 7 7730U with GCC 13.3.0 Release, current AVX2 one-byte latency ranged from 0.387 to 3.983 microseconds across profiles; 136-byte latency ranged from 1.102 to 7.790 microseconds. Matched 4096-byte throughput ranged from 906.5 MiB/s (16-byte key) to 111.2 MiB/s (256-byte key). Current fixed eight-lane measurements had 3.48x median batch speedup over eight sequential AVX2 calls; flexible batch speedup ranged from approximately 1.00x at one lane to 3.09x at eight lanes. Earlier recovered parallel runs have incomplete hardware provenance and are marked separately. Parallel derivation remains experimental verification functionality and is not included in the public API. Full measurements and stack/code-size figures are in [performance](docs/PERFORMANCE.md). Constant-time evaluation used GCC and Clang, Valgrind taint analysis, dudect, and assembly inspection; the finite results and limitations are in [security analysis](docs/SECURITY_ANALYSIS.md).

## Security and licensing

Local identities and controller equivalences, deterministic conditional differentials, unit-magnitude conditional linear correlations, counter-translation invariance, and the inconclusive solver results are recorded rather than hidden. Statistical tests do not establish pseudorandomness. Supported key size does not establish a matching security strength, and deterministic derivation creates no entropy. No security equivalence to SHAKE256 has been established.

Original Mutavex code is licensed under Apache-2.0; see [`LICENSE`](LICENSE). External verification and benchmark tools remain separate optional software described in [`THIRD_PARTY_NOTICES.md`](THIRD_PARTY_NOTICES.md).

## Browser playground

The [Mutavex Playground](docs/demo/index.html) compiles and runs the production scalar C implementation as WebAssembly. Derivations run locally in the browser; the page does not transmit or persist entered keys. Treat it as a demonstration only and do not enter production secrets.

To rebuild the WebAssembly assets with Emscripten from the repository root:

```sh
emcc -O3 -std=c11 -Iinclude src/mutavex.c docs/demo/wasm_api.c \
  -sMODULARIZE=1 -sEXPORT_NAME=MutavexModule -sALLOW_MEMORY_GROWTH=1 \
  -sEXPORTED_FUNCTIONS='["_mutavex_demo_derive","_malloc","_free"]' \
  -o docs/demo/mutavex.js
```

Serve `docs/demo/` over HTTP (for example, `python3 -m http.server 8000 --directory docs/demo`) and open `http://localhost:8000`. Static GitHub Pages can serve this directory; hosting has not been activated by this project.

# Mutavex

Mutavex is a standalone C11 experimental keyed derivation primitive. It maps a supported binary key and an explicit binary context to deterministic, variable-length output.

## Characteristics

- Key profiles: 16, 32, 64, 128, and 256 bytes.
- Binary contexts, from empty through `UINT32_MAX` bytes, subject to platform addressability.
- Any caller-supported output length; shorter outputs are exact prefixes of longer outputs.
- Portable scalar backend by default; AVX2 is an explicitly selected x86 backend with CPU and operating-system support checked at configuration.
- Bounded local state, no production heap allocation, and no external production dependencies.

## Use

```c
#include <mutavex.h>
#include <stdint.h>

int main(void)
{
    uint8_t key[32] = {0};
    const uint8_t context[] = {0x00, 0x7f, 0xff};
    uint8_t output[64];

    return mutavex_derive(key, sizeof key, context, sizeof context,
                          output, sizeof output) ? 0 : 1;
}
```

The API and argument rules are declared in [`include/mutavex.h`](include/mutavex.h).

## Build and install

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release
cmake --install build --prefix install
```

The default `Mutavex::mutavex` target is portable C11. Select the AVX2 library with `-DMUTAVEX_BUILD_AVX2=ON`. Tests use Python 3.10 or later; run them with `ctest --test-dir build -C Release --output-on-failure`. See [verification](docs/VERIFICATION.md) for optional mathematical and solver-backed checks and their dependencies.

## Playground

The [Playground source](docs/demo/index.html) runs the production scalar implementation compiled to WebAssembly. GitHub Pages hosting is not configured. Follow the [local serving and WebAssembly rebuild instructions](docs/VERIFICATION.md#playground) to run it on your machine; the page does not transmit or persist entered keys.

## Verification and performance

Native and independent-reference checks cover supported inputs, frozen vectors, mathematical properties, and documented boundary cases. Independent verification has used Z3, Bitwuzla, CryptoMiniSat, CLAASP, and SageMath. Selected cell properties were solver-verified; the composed pair-inverse query was inconclusive. The retained bounded analyses include empirical and solver results with their limitations. They do not establish overall cryptographic security.

The newest matched secure-clearing comparison is retained with raw data, but unrelated CPU-bound work was active on other cores during those runs; it is treated as diagnostic, not as a reliable current-performance result. The short-output latency target is not established by that campaign. See [performance documentation](docs/PERFORMANCE.md) for its limitations and historical measurements, which are not current-performance claims.

## Documentation

- [Mathematical specification](docs/MATHEMATICAL_SPECIFICATION.md)
- [Verification methods and results](docs/VERIFICATION.md)
- [Performance and memory measurements](docs/PERFORMANCE.md)
- [Security analysis and limitations](docs/SECURITY_ANALYSIS.md)

## Security status

Mutavex is an experimental keyed derivation primitive. Its implementation and selected mathematical properties have undergone extensive testing and partial formal verification. Its cryptographic security has not been established. It is not recommended as a replacement for standardized cryptographic primitives in security-critical production systems.

## License

Mutavex is licensed under Apache-2.0. Optional benchmark and verification tools are separate dependencies; see [`THIRD_PARTY_NOTICES.md`](THIRD_PARTY_NOTICES.md).

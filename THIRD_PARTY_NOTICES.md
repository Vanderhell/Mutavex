# Third-party software notices

The production library is original Mutavex C11 code, licensed under Apache-2.0, and has no external runtime dependencies. The following separately installed tools were used for optional measurements, the browser demonstration build, and verification. None is a production runtime dependency; only the generated Emscripten loader/wasm is included for the local browser demo.

| Component | Recorded version | Use | License and upstream |
|---|---|---|---|
| OpenSSL EVP | 3.0.13 | Optional benchmark-only SHAKE256 comparator; required only when `MUTAVEX_BUILD_BENCHMARKS=ON` | Apache-2.0 for this release; [versioned license](https://github.com/openssl/openssl/blob/openssl-3.0.13/LICENSE.txt) |
| CPython | 3.12.3 / 3.14.6 | Verification scripts | PSF License; [license](https://docs.python.org/3/license.html) |
| Z3 | 4.8.12 observed | Optional symbolic bit-vector checks | MIT; [versioned license](https://github.com/Z3Prover/z3/blob/z3-4.8.12/LICENSE.txt) |
| Bitwuzla | 0.11.1 | Optional exact bit-vector checks | MIT; [upstream license](https://github.com/bitwuzla/bitwuzla/blob/main/COPYING) |
| CryptoMiniSat Python binding | 5.18.1 | Optional Boolean SAT cross-check | MIT for the upstream default build; [license statement](https://github.com/msoos/cryptominisat) |
| CLAASP | 3.0.0 | Optional concrete model cross-check | GPL-3.0; [upstream license](https://github.com/Crypto-TII/claasp/blob/main/LICENSE) |
| SageMath | 10.10 | Optional CLAASP runtime | GPL-3.0; [license information](https://doc.sagemath.org/html/en/reference/history_and_license/index.html) |
| CMake | 3.20+ | Build tool | BSD-3-Clause; [upstream licensing](https://cmake.org/licensing/) |
| Valgrind Memcheck | 3.22.0 | Optional local taint/undefined-input analysis harness | GPL-3.0-or-later; [upstream license](https://sourceware.org/git/?p=valgrind.git;a=blob_plain;f=COPYING;hb=HEAD) |
| dudect | upstream revision `dc269651fb2567e46755cfb2a13d3875592968b5` | Optional fixed-length timing analysis harness; fetched by CMake only when explicitly enabled, or supplied as a local checkout | MIT; [upstream license](https://github.com/oreparaz/dudect/blob/dc269651fb2567e46755cfb2a13d3875592968b5/LICENSE) |
| Emscripten | 3.1.6 (Debian 3.1.6~dfsg-7) | WebAssembly build tool; generated browser loader is included with the demo | MIT or University of Illinois/NCSA; [Debian copyright record](https://sources.debian.org/src/emscripten/3.1.6~dfsg-7/debian/copyright/) |

The GPL components are separate verification tools and are not copied, linked, or relicensed with Mutavex. OpenSSL is linked only to the optional benchmark executables. Emscripten's generated JavaScript loader is distributed under its applicable upstream license, separate from Mutavex's Apache-2.0 code. Production consumers need only a C11 compiler and the Mutavex library.

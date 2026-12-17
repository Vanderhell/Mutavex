# Third-party software notices

The production library is original Mutavex C11 code, licensed under Apache-2.0, and has no external runtime dependencies. The following separately installed tools were used for optional measurements and verification; none are bundled or linked into production.

| Component | Recorded version | Use | License and upstream |
|---|---|---|---|
| OpenSSL EVP | 3.0.13 | Historical benchmark-only SHAKE256 comparator; not required by the retained benchmark target | Apache-2.0 for this release; [versioned license](https://github.com/openssl/openssl/blob/openssl-3.0.13/LICENSE.txt) |
| CPython | 3.12.3 / 3.14.6 | Verification scripts | PSF License; [license](https://docs.python.org/3/license.html) |
| Z3 | 4.8.12 observed | Optional symbolic bit-vector checks | MIT; [versioned license](https://github.com/Z3Prover/z3/blob/z3-4.8.12/LICENSE.txt) |
| Bitwuzla | 0.11.1 | Optional exact bit-vector checks | MIT; [upstream license](https://github.com/bitwuzla/bitwuzla/blob/main/COPYING) |
| CryptoMiniSat Python binding | 5.18.1 | Optional Boolean SAT cross-check | MIT for the upstream default build; [license statement](https://github.com/msoos/cryptominisat) |
| CLAASP | 3.0.0 | Optional concrete model cross-check | GPL-3.0; [upstream license](https://github.com/Crypto-TII/claasp/blob/main/LICENSE) |
| SageMath | 10.10 | Optional CLAASP runtime | GPL-3.0; [license information](https://doc.sagemath.org/html/en/reference/history_and_license/index.html) |
| CMake | 3.20+ | Build tool | BSD-3-Clause; [upstream licensing](https://cmake.org/licensing/) |

The GPL components are separate verification tools and are not copied, linked, or relicensed with Mutavex. OpenSSL is used only by the optional benchmark infrastructure. Production consumers need only a C11 compiler and the Mutavex library.

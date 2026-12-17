# Verification summary

The public distribution retains descriptive native tests, an independent Python reference, mathematical analysis sources, frozen final-construction vectors, and sanitized numerical summaries. The production library exports one function. Internal verification access is confined to test-only translation units.

## Implementation checks

Recorded campaigns include 100,000+ cell inverse cases, 16,000 permutation inversion states with both identities checked, 1,600 direct permutation/reference comparisons, 1,000 derivation/reference comparisons, and 800,000 AVX2 cell-lane comparisons. Output dependency checks covered requested prefixes; key/context bit influence covered 27,776 key-bit and 14,480 context-bit changes per construction.

Solver-backed checks are opt-in as `test_symbolic_properties` and `test_formal_properties` behind `MUTAVEX_BUILD_FORMAL_VERIFICATION`. Enabling this option checks all imports at configure time and fails clearly if a dependency is missing. The default configuration registers four tests, the optional native analysis configuration registers five further tests, and the optional solver configuration registers two solver tests. Release and sanitizer results are recorded in `evidence/verification_summary.json`.

## Mathematical analyses

The retained analyses include 4,194,304 cell Walsh coefficients, 131,072 exact cell differential rows, 1,048,576 paired-cell baselines, 4,096 full-derivation linear observations per recorded campaign, 1,118,464 context cube derivations, 63,488 related-key single-bit comparisons, 31,744 mixed key/context derivatives, 4,096 cross-profile comparisons, and 328,960 restricted reconstruction candidates. These are finite checks and bounded model queries, not security proofs.

Selected Bitwuzla properties were UNSAT, including cell inversion, `b==c` identity, MSB differential, conditional XOR differential, and affine least-significant-bit relations. The unrestricted direct paired inverse query was UNKNOWN at its 30-second bound; the two cell inverse obligations compose to the pair inverse. CryptoMiniSat independently reported selected inverse and MSB differential negations UNSAT and controller equivalence SAT. The exact Bitwuzla/CryptoMiniSat findings and query times are in `evidence/formal_model_checks.json`. CLAASP/Sage concrete checking completed all 64 cell and 64 pair comparisons. Results are in `evidence/claasp_sage_verification.json`.

## Reproduction

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=ON
cmake --build build --config Release
ctest --test-dir build -C Release --output-on-failure
```

Native mathematical analyses are enabled with `-DMUTAVEX_BUILD_MATHEMATICAL_VERIFICATION=ON`. Solver-backed checks are separately enabled with `-DMUTAVEX_BUILD_FORMAL_VERIFICATION=ON`; configuration fails with a direct dependency diagnostic when required Python modules are missing. Generated numerical output is written under the build directory.

The 29 MB controller configuration corpus is stored losslessly as `evidence/controller-configurations.csv.gz` and expanded into the build directory using Python's standard-library gzip support. Verify the complete source manifest with `python verification/verify_manifest.py .`; ordinary test execution only verifies and never rewrites it.

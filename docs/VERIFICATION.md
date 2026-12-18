# Verification summary

The public distribution retains descriptive native tests, an independent Python reference, mathematical analysis sources, frozen final-construction vectors, and sanitized numerical summaries. The production library exports one function. Internal verification access is confined to test-only translation units.

## Implementation checks

Recorded campaigns include 100,000+ cell inverse cases, 16,000 permutation inversion states with both identities checked, 1,600 direct permutation/reference comparisons, 1,000 derivation/reference comparisons, and 800,000 AVX2 cell-lane comparisons. Output dependency checks covered requested prefixes; key/context bit influence covered 27,776 key-bit and 14,480 context-bit changes per construction.

Solver-backed checks are opt-in as `test_symbolic_properties` and `test_formal_properties` behind `MUTAVEX_BUILD_FORMAL_VERIFICATION`. Enabling that option checks all imports at configure time and fails clearly if a dependency is missing. The default scalar configuration registers four tests; enabling the AVX2 backend adds one API/reference test. Optional native mathematical analysis adds seven tests: two bounded stage analyses plus five native property suites. The stage analyses require `z3-solver`, which CMake checks explicitly at configuration time. Optional formal analysis adds two solver tests and checks its dependencies separately. The registered test inventory depends on these explicit options; there are no silently omitted registered tests. Release and sanitizer results are recorded in `evidence/verification_summary.json`.

## Mathematical analyses

The retained analyses include 4,194,304 cell Walsh coefficients, 131,072 exact cell differential rows, 1,048,576 paired-cell baselines, 4,096 full-derivation linear observations per recorded campaign, 1,118,464 context cube derivations, 63,488 related-key single-bit comparisons, 31,744 mixed key/context derivatives, 4,096 cross-profile comparisons, and 328,960 restricted reconstruction candidates. These are finite checks and bounded model queries, not security proofs.

The reduced-stage test covers every stage prefix from one to the full `2D` schedule, all four domains, and all five profiles. The retained run contains 1,664 paired baselines, 3,328 baseline/modified prefix comparisons, 3,328 reduced full-initialization derivation comparisons, 320 context-state reference comparisons, and 208 bounded Z3 pair-local queries (179 SAT witnesses validated by production C and the independent Python reference, 29 UNKNOWN at 1,000 ms). A separate exact affine-subspace analysis enumerates 4- and 8-bit input subspaces over all profiles and domains, compares 136,192 differential pairs and computes 335,872 restricted Walsh coefficients. It includes every stage-prefix endpoint for 4-bit subspaces and checkpoints 2, D, and 2D for 8-bit subspaces. A further 60 two-stage Z3 trail queries and 7 key/context reachability queries all returned UNKNOWN at their configured 250 ms limits. Results are in [`multistage_differential_linear.json.gz`](../evidence/multistage_differential_linear.json.gz) and [`restricted_reachability.json`](../evidence/restricted_reachability.json); interpretation and limitations are in the [security analysis](SECURITY_ANALYSIS.md).

Reproduce the reduced-stage native/reference and bounded solver campaign with:

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=ON \
  -DMUTAVEX_BUILD_AVX2=ON -DMUTAVEX_BUILD_MATHEMATICAL_VERIFICATION=ON
cmake --build build --config Release
ctest --test-dir build -R test_reduced_stage_analysis --output-on-failure
ctest --test-dir build -R test_multistage_analysis --output-on-failure
```

These tests require the optional Python `z3-solver` package. Each new bounded query uses a fixed timeout; they do not search for a full attack. Enumeration is exact only over its explicitly recorded affine subspaces, not over the unrestricted state space.

Constant-time diagnostics for the pre-hardening production implementation include GCC 13.3.0 and Clang 18.1.3 Release builds, Valgrind Memcheck taint runs (45 fixed public-length/profile combinations per backend/compiler), dudect (180 groups, 20,000 measurements each), positive controls, and GCC/Clang optimized-object inspection. These dudect results predate explicit-buffer secure erasure and do not evaluate the hardened implementation. The recorded largest absolute dudect statistics were 2.91 and 2.92; every secret-dependent-branch positive control was detected. These finite checks do not prove universal constant-time behavior. Raw records and summary are in [`dudect_raw.txt.gz`](../evidence/dudect_raw.txt.gz), [`dudect_timing.csv`](../evidence/dudect_timing.csv), and [`taint_analysis.json`](../evidence/taint_analysis.json).

When `MUTAVEX_BUILD_DUDECT_TEST=ON`, CMake fetches dudect from its pinned upstream commit `dc269651fb2567e46755cfb2a13d3875592968b5`. For an offline build, set `MUTAVEX_DUDECT_SOURCE_DIR` to a checkout of that exact revision. dudect remains verification-only and is not linked into the library.

The local browser demo was exercised in headless Microsoft Edge: five frozen-vector outputs (one per profile), 12 interface/input controls, and no non-local network requests. The test can be run with a local static server and Chromium-compatible DevTools endpoint using `node verification/test_browser_demo.cjs`; its sanitized result is in [`browser_demo_test.json`](../evidence/browser_demo_test.json).

## Playground

The demo is a local static page; GitHub Pages hosting is not configured. To rebuild its WebAssembly module from the production scalar C source, install Emscripten and run from the repository root:

```sh
emcc -O3 -std=c11 -I include src/mutavex.c docs/demo/wasm_api.c \
  -sALLOW_MEMORY_GROWTH=1 \
  -sEXPORTED_FUNCTIONS='["_mutavex_demo_derive","_malloc","_free"]' \
  -sEXPORTED_RUNTIME_METHODS=HEAPU8 \
  -sMODULARIZE=1 -sEXPORT_NAME=MutavexModule \
  -o docs/demo/mutavex.js
```

Emscripten writes `docs/demo/mutavex.js` and `docs/demo/mutavex.wasm`. Serve the directory over HTTP (the page cannot load WebAssembly directly from `file://`) and open the local address:

```sh
python3 -m http.server 8000 --directory docs/demo
```

Open `http://localhost:8000/`. All key derivation remains in the browser.

Selected Bitwuzla properties were UNSAT, including cell inversion, `b==c` identity, MSB differential, conditional XOR differential, and affine least-significant-bit relations. The unrestricted direct paired inverse query was UNKNOWN at its 30-second bound; the two cell inverse obligations compose to the pair inverse. CryptoMiniSat independently reported selected inverse and MSB differential negations UNSAT and controller equivalence SAT. The exact Bitwuzla/CryptoMiniSat findings and query times are in `evidence/formal_model_checks.json`. CLAASP/Sage concrete checking completed all 64 cell and 64 pair comparisons. Results are in `evidence/claasp_sage_verification.json`.

## Reproduction

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=ON
cmake --build build --config Release
ctest --test-dir build -C Release --output-on-failure
```

Native mathematical analyses are enabled with `-DMUTAVEX_BUILD_MATHEMATICAL_VERIFICATION=ON`. Solver-backed checks are separately enabled with `-DMUTAVEX_BUILD_FORMAL_VERIFICATION=ON`; configuration fails with a direct dependency diagnostic when required Python modules are missing. Generated numerical output is written under the build directory.

The 29 MB controller configuration corpus is stored losslessly as `evidence/controller-configurations.csv.gz` and expanded into the build directory using Python's standard-library gzip support. Verify the complete source manifest with `python verification/verify_manifest.py .`; ordinary test execution only verifies and never rewrites it.

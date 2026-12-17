# Security analysis and limitations

> Mutavex is an experimental keyed derivation primitive. Its implementation and selected mathematical properties have undergone extensive testing and partial formal verification. Its cryptographic security has not been established. It is not recommended as a replacement for standardized cryptographic primitives in security-critical production systems.

The mathematical specification is public. Independent external solvers were used, but independent expert cryptanalysis has not been completed. Apache-2.0 licensing is not a security certification.

## Verified mathematical properties and structural observations

- When the controller words satisfy `b == c`, the adaptive cell is the identity: `M(a,c,c)=a`.
- Exact conditional cell differential analysis found deterministic relations for selected controller configurations. These are local conditional properties, not complete-output attacks.
- Cell-level Walsh analysis found unit-magnitude conditional correlations. These do not imply a full keyed-output distinguisher.
- Solver searches found distinct controller words with equal `(selector, correction, rotation)` configurations and a nontrivial identity configuration; native checks reproduced the local cell behavior.
- XOR counter injection gives `OUT(S XOR J(a),b)=OUT(S,a XOR b)` for arbitrary internal states. It does not show translated states are reachable from valid keys and contexts.
- Public output reveals fewer bits than the complete internal state; arbitrary completion/reconstruction counts are not counts of reachable key/context states.

## Empirical and inconclusive results

Finite differential, linear, cube, related-key, and cross-profile samples are diagnostics only. A recorded full-derivation linear campaign observed maximum absolute bias 0.0140380859375; none crossed that campaign's declared simultaneous threshold. This does not establish pseudorandomness.

Bitwuzla and CryptoMiniSat verified selected cell inverse and differential obligations as UNSAT. The unrestricted combined pair inversion query returned UNKNOWN at 30 seconds; decomposed cell obligations were UNSAT. Restricted small-key searches are positive controls, not full-key attacks. Solver timeouts do not demonstrate security. CLAASP/Sage concrete cross-checks are recorded from a separate environment.

Security equivalence to SHAKE256 has not been established. Larger supported keys do not imply corresponding security strength; deterministic derivation does not create entropy.

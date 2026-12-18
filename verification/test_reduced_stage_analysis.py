"""Bounded reduced-stage experiments against production cells and reference.py."""

import argparse
import ctypes
import json
import random
import statistics
import time
from pathlib import Path

import reference as ref

try:
    import z3
except ImportError as exc:  # explicit test failure, never silently skip
    raise SystemExit(f"reduced-stage exact trail search requires z3-solver: {exc}")

SEED_STATE = 0xD17E5EED
SEED_KEYCTX = 0xA91C4F27
PROFILES = (16, 32, 64, 128, 256)
DOMAIN_ITEMS = tuple(ref.DOMAINS.items())
SAMPLES_PER_PREFIX = 8
SOLVER_TIMEOUT_MS = 1000


def load_adapter(path: Path):
    lib = ctypes.CDLL(str(path))
    u8p = ctypes.POINTER(ctypes.c_uint8)
    u32p = ctypes.POINTER(ctypes.c_uint32)
    lib.mutavex_test_cell.argtypes = [ctypes.c_uint32] * 3
    lib.mutavex_test_cell.restype = ctypes.c_uint32
    lib.mutavex_test_permute_prefix.argtypes = [u32p, ctypes.c_size_t,
                                                ctypes.c_uint32, ctypes.c_uint]
    lib.mutavex_test_permute_prefix.restype = ctypes.c_int
    lib.mutavex_test_reduced_derive.argtypes = [u8p, ctypes.c_size_t, u8p,
                                               ctypes.c_size_t, ctypes.c_uint, u8p]
    lib.mutavex_test_reduced_derive.restype = ctypes.c_int
    lib.mutavex_test_context_state.argtypes = [u8p, ctypes.c_size_t, u8p,
                                               ctypes.c_size_t, u32p,
                                               ctypes.c_size_t,
                                               ctypes.POINTER(ctypes.c_size_t)]
    lib.mutavex_test_context_state.restype = ctypes.c_int
    return lib


def u8(data: bytes):
    return (ctypes.c_uint8 * max(1, len(data))).from_buffer_copy(data or b"\0")


def native_prefix(lib, state, domain, stages):
    buf = (ctypes.c_uint32 * len(state))(*state)
    if not lib.mutavex_test_permute_prefix(buf, len(state), domain, stages):
        raise AssertionError("production stage adapter rejected valid prefix")
    return list(buf)


def native_state(lib, key, context):
    n = max(16, 2 * (len(key) // 4))
    state = (ctypes.c_uint32 * n)()
    count = ctypes.c_size_t()
    if not lib.mutavex_test_context_state(u8(key), len(key), u8(context),
                                         len(context), state, n,
                                         ctypes.byref(count)):
        raise AssertionError("production context-state adapter rejected valid input")
    return list(state[:count.value])


def native_reduced_output(lib, key, context, stages):
    out = (ctypes.c_uint8 * 32)()
    if not lib.mutavex_test_reduced_derive(u8(key), len(key), u8(context),
                                          len(context), stages, out):
        raise AssertionError("production reduced derivation rejected valid input")
    return bytes(out)


def z3_rol(x, r):
    return (x << r) | z3.LShR(x, z3.BitVecVal(32, 32) - r)


def z3_cell(a, b, c):
    u = (b ^ c) * z3.BitVecVal(ref.MUL, 32)
    v = u ^ z3.LShR(u, z3.BitVecVal(16, 32))
    r = v & z3.BitVecVal(31, 32)
    q = z3.LShR(v, z3.BitVecVal(6, 32)) & z3.BitVecVal(31, 32)
    mask = z3.If(z3.Extract(5, 5, v) == z3.BitVecVal(1, 1),
                 z3.BitVecVal(ref.MASK, 32), z3.BitVecVal(0, 32))
    d = z3_rol(v + z3.BitVecVal(c, 32), q) ^ b
    z = (a + (d & ~mask)) ^ (d & mask)
    return z3_rol(z, r)


def bounded_pair_trail(lib, profile_bytes, domain, stage_count, n, depth):
    stage = stage_count - 1
    dimension = ref.dimension(stage, depth, domain)
    i, j = 0, 1 << dimension
    c = (domain + ref.GAMMA * (1 + n * stage + i)) & ref.MASK
    e = (domain + ref.GAMMA * (1 + n * stage + j)) & ref.MASK
    a, b = z3.BitVec("a", 32), z3.BitVec("b", 32)
    d_in = 1 << 31
    a1 = z3_cell(a, b, c)
    b1 = z3_cell(b, a1, e)
    ap = z3_cell(a ^ z3.BitVecVal(d_in, 32), b, c)
    bp = z3_cell(b, ap, e)
    solver = z3.Solver()
    solver.set(timeout=SOLVER_TIMEOUT_MS)
    solver.add((a1 ^ ap) == z3.BitVecVal(1, 32))
    solver.add((b1 ^ bp) == z3.BitVecVal(0, 32))
    started = time.monotonic()
    result = solver.check()
    elapsed_ms = (time.monotonic() - started) * 1000.0
    record = {"key_bytes": profile_bytes, "state_words": n,
              "domain": domain, "stage_count": stage_count,
              "stage_index": stage, "pair_i": i, "pair_j": j,
              "input_delta_a": d_in, "input_delta_b": 0,
              "target_delta_a1": 1, "target_delta_b1": 0,
              "status": str(result), "elapsed_ms": elapsed_ms,
              "timeout_ms": SOLVER_TIMEOUT_MS}
    if result == z3.sat:
        model = solver.model()
        av, bv = model.eval(a).as_long(), model.eval(b).as_long()
        actual_a = lib.mutavex_test_cell(av, bv, c)
        actual_b = lib.mutavex_test_cell(bv, actual_a, e)
        actual_ap = lib.mutavex_test_cell(av ^ d_in, bv, c)
        actual_bp = lib.mutavex_test_cell(bv, actual_ap, e)
        if (actual_a ^ actual_ap, actual_b ^ actual_bp) != (1, 0):
            raise AssertionError("SAT trail witness failed native cell verification")
        ref_a = ref.cell(av, bv, c)
        ref_b = ref.cell(bv, ref_a, e)
        ref_ap = ref.cell(av ^ d_in, bv, c)
        ref_bp = ref.cell(bv, ref_ap, e)
        if (ref_a, ref_b, ref_ap, ref_bp) != (actual_a, actual_b, actual_ap, actual_bp):
            raise AssertionError("SAT trail witness differs from independent Python cell reference")
        record["witness_a"] = av
        record["witness_b"] = bv
        record["native_verified"] = True
        record["reference_verified"] = True
    return record


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--adapter", required=True, type=Path)
    parser.add_argument("--evidence-dir", required=True, type=Path)
    args = parser.parse_args()
    lib = load_adapter(args.adapter)
    state_rng = random.Random(SEED_STATE)
    key_rng = random.Random(SEED_KEYCTX)
    aggregate = {"seed_state": hex(SEED_STATE), "seed_key_context": hex(SEED_KEYCTX),
                 "samples_per_prefix": SAMPLES_PER_PREFIX,
                 "solver_timeout_ms": SOLVER_TIMEOUT_MS,
                 "differential": {"paired_baselines": 0, "prefix_state_comparisons": 0,
                                  "full_prefix_checks": 0, "complete_collisions": 0,
                                  "affected_words": [], "affected_bits": [],
                                  "per_domain_profile_stage": []},
                 "reduced_output": {"comparisons": 0, "full_stage_matches": 0,
                                    "per_profile": []},
                 "reachability": {"context_states_checked": 0,
                                  "context_state_reference_matches": 0,
                                  "complete_state_collisions": 0,
                                  "translated_states_matching_sampled_valid_state": 0,
                                  "sampled_translations": 0},
                 "solver_controls": {}, "pair_trails": [],
                 "linear_multistage": {"exact_joint_correlations_computed": 0,
                                       "status": "NOT_COMPUTED; local Walsh evidence is retained, and local conditional correlations were not multiplied"}}

    # Solver positive and negative controls are executed before trail queries.
    x = z3.BitVec("control_x", 32)
    s = z3.Solver(); s.set(timeout=SOLVER_TIMEOUT_MS); s.add(x == x)
    aggregate["solver_controls"]["sat_identity"] = str(s.check())
    s = z3.Solver(); s.set(timeout=SOLVER_TIMEOUT_MS); s.add(x != x)
    aggregate["solver_controls"]["unsat_contradiction"] = str(s.check())
    if aggregate["solver_controls"] != {"sat_identity": "sat", "unsat_contradiction": "unsat"}:
        raise AssertionError("Z3 positive/negative controls failed")

    for key_len in PROFILES:
        n = max(16, 2 * (key_len // 4)); depth = n.bit_length() - 1
        for domain_name, domain in DOMAIN_ITEMS:
            for stage_count in range(1, 2 * depth + 1):
                changed_words, changed_bits = [], []
                collisions = 0
                for case in range(SAMPLES_PER_PREFIX):
                    if case == 0:
                        state = [0] * n
                    elif case == 1:
                        state = [ref.MASK] * n
                    elif case == 2:
                        state = [0xAAAAAAAA if i % 2 == 0 else 0x55555555 for i in range(n)]
                    else:
                        state = [state_rng.getrandbits(32) for _ in range(n)]
                    changed = state.copy()
                    word = (case * 13 + stage_count * 7) % n
                    bit = (case * 11 + stage_count) & 31
                    if case != 4:
                        changed[word] ^= 1 << bit
                    want_a = ref.permute_prefix(state, domain, stage_count)
                    want_b = ref.permute_prefix(changed, domain, stage_count)
                    got_a = native_prefix(lib, state, domain, stage_count)
                    got_b = native_prefix(lib, changed, domain, stage_count)
                    if got_a != want_a or got_b != want_b:
                        raise AssertionError(("reduced permutation mismatch", key_len,
                                              domain_name, stage_count, case))
                    if state != changed and got_a == got_b:
                        collisions += 1
                    delta = [a ^ b for a, b in zip(got_a, got_b)]
                    changed_words.append(sum(x != 0 for x in delta))
                    changed_bits.append(sum(x.bit_count() for x in delta))
                    aggregate["differential"]["paired_baselines"] += 1
                    aggregate["differential"]["prefix_state_comparisons"] += 2
                    if stage_count == 2 * depth:
                        if got_a != ref.permute(state, domain) or got_b != ref.permute(changed, domain):
                            raise AssertionError("full-stage prefix differs from frozen reference")
                        aggregate["differential"]["full_prefix_checks"] += 2
                aggregate["differential"]["complete_collisions"] += collisions
                if collisions:
                    raise AssertionError(("distinct permutation states collided", key_len,
                                          domain_name, stage_count))
                aggregate["differential"]["affected_words"].extend(changed_words)
                aggregate["differential"]["affected_bits"].extend(changed_bits)
                aggregate["differential"]["per_domain_profile_stage"].append({
                    "key_bytes": key_len, "state_words": n, "domain": domain_name,
                    "stage_count": stage_count, "cases": SAMPLES_PER_PREFIX,
                    "affected_words_min": min(changed_words),
                    "affected_words_max": max(changed_words),
                    "affected_words_mean": statistics.fmean(changed_words),
                    "affected_bits_min": min(changed_bits),
                    "affected_bits_max": max(changed_bits),
                    "affected_bits_mean": statistics.fmean(changed_bits)})

        # Full key/context initialization followed by every reduced OUT prefix.
        context_lengths = (0, 1, 31, 32, 33, 64, 65, 136)
        for stage_count in range(1, 2 * depth + 1):
            for case in range(64):
                key = bytes(key_rng.getrandbits(8) for _ in range(key_len))
                context_len = context_lengths[(stage_count + case) % len(context_lengths)]
                context = bytes(key_rng.getrandbits(8) for _ in range(context_len))
                initial = ref.initialize(key, len(context))
                bound = ref.bind_context(initial, context)
                expected_words = ref.permute_prefix(bound, ref.DOMAINS["OUT"], stage_count)[:8]
                expected = b"".join(w.to_bytes(4, "little") for w in expected_words)
                actual = native_reduced_output(lib, key, context, stage_count)
                if actual != expected:
                    raise AssertionError(("reduced derivation mismatch", key_len,
                        stage_count, case, key.hex(), context.hex(), expected.hex(), actual.hex()))
                aggregate["reduced_output"]["comparisons"] += 1
                if stage_count == 2 * depth:
                    full = ref.output_block(bound, 0)
                    if actual != full:
                        raise AssertionError("full-stage reduced output differs from frozen output")
                    aggregate["reduced_output"]["full_stage_matches"] += 1
            aggregate["reduced_output"]["per_profile"].append({
                "key_bytes": key_len, "state_words": n, "stage_count": stage_count,
                "context_lengths_covered": list(context_lengths), "cases": 64,
                "output_bytes_compared": 32, "native_reference_equal": True})

        # Valid-state reachability sample for the counter-translation candidate.
        sample_states = {}
        contexts = []
        distinct_contexts = set()
        profile_collisions = 0
        for index in range(64):
            context_len = 0 if index == 0 else context_lengths[1 + ((index - 1) % (len(context_lengths) - 1))]
            context = bytes(key_rng.getrandbits(8) for _ in range(context_len))
            contexts.append(context)
            if context in distinct_contexts:
                continue
            distinct_contexts.add(context)
            got = native_state(lib, key, context)
            expected = ref.bind_context(ref.initialize(key, len(context)), context)
            if got != expected:
                raise AssertionError(("context-state mismatch", key_len, index))
            encoded = tuple(got)
            if encoded in sample_states:
                aggregate["reachability"]["complete_state_collisions"] += 1
                profile_collisions += 1
            sample_states[encoded] = index
            aggregate["reachability"]["context_states_checked"] += 1
            aggregate["reachability"]["context_state_reference_matches"] += 1
        if profile_collisions:
            raise AssertionError(("distinct sampled contexts produced equal states", key_len))
        for index, context in enumerate(contexts):
            state = ref.bind_context(ref.initialize(key, len(context)), context)
            for counter in (1, 0x100000000, 0xFFFFFFFFFFFFFFFF):
                candidate = state.copy()
                candidate[-2] ^= counter & ref.MASK
                candidate[-1] ^= (counter >> 32) & ref.MASK
                aggregate["reachability"]["sampled_translations"] += 1
                if tuple(candidate) in sample_states and sample_states[tuple(candidate)] != index:
                    aggregate["reachability"]["translated_states_matching_sampled_valid_state"] += 1

        for domain_name, domain in DOMAIN_ITEMS:
            for stage_count in range(1, 2 * depth + 1):
                aggregate["pair_trails"].append(
                    bounded_pair_trail(lib, key_len, domain, stage_count, n, depth) |
                    {"domain_name": domain_name})

    statuses = {}
    for trail in aggregate["pair_trails"]:
        statuses[trail["status"]] = statuses.get(trail["status"], 0) + 1
    aggregate["pair_trail_status_counts"] = statuses
    aggregate["attack_interpretation"] = (
        "SAT entries are concrete local two-cell differential characteristics and were checked against both the native cell and independent Python reference. "
        "This experiment does not estimate their probability, combine local probabilities, or establish a distinguisher. "
        "UNKNOWN is inconclusive. No multi-stage joint linear correlations were computed.")
    args.evidence_dir.mkdir(parents=True, exist_ok=True)
    target = args.evidence_dir / "reduced_stage_analysis.json"
    target.write_text(json.dumps(aggregate, indent=2) + "\n", encoding="utf-8")
    print(json.dumps({"state_pair_baselines": aggregate["differential"]["paired_baselines"],
                      "prefix_comparisons": aggregate["differential"]["prefix_state_comparisons"],
                      "reduced_output_comparisons": aggregate["reduced_output"]["comparisons"],
                      "context_states": aggregate["reachability"]["context_states_checked"],
                      "solver_statuses": statuses, "evidence": str(target)}, indent=2))


if __name__ == "__main__":
    main()

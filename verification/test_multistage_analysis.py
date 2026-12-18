"""Exact bounded subspace differential/Walsh analysis and SMT reachability."""

import argparse
import ctypes
import gzip
import hashlib
import json
import random
import time
from collections import Counter
from pathlib import Path

import reference as ref
import z3
from test_reduced_stage_analysis import load_adapter, native_prefix, native_state, z3_cell

SEED = 0x6D75746176657831
PROFILES = (16, 32, 64, 128, 256)
DOMAIN_ITEMS = tuple(ref.DOMAINS.items())
SMALL_BITS = (0, 1, 2, 31)
LARGE_BITS = (0, 1, 2, 3, 4, 5, 6, 31)
REACHABILITY_TIMEOUT_MS = 250
TRAIL_TIMEOUT_MS = 250


def native_window(lib, state, domain, first_stage, stage_count):
    buf = (ctypes.c_uint32 * len(state))(*state)
    if not lib.mutavex_test_permute_window(buf, len(state), domain,
                                           first_stage, stage_count):
        raise AssertionError("production stage-window adapter rejected valid input")
    return list(buf)


def state_bytes(words):
    return b"".join((word & ref.MASK).to_bytes(4, "little") for word in words)


def state_bit(word_list, word, bit):
    return (word_list[word] >> bit) & 1


def parity(value):
    return value.bit_count() & 1


def exact_campaign(lib, rng, profile_bytes, domain_name, domain, stage_count,
                   bit_positions, label):
    n = max(16, 2 * (profile_bytes // 4))
    depth = n.bit_length() - 1
    varying_word = (stage_count * 7 + len(domain_name) * 13 + profile_bytes) % n
    varying_mask = sum(1 << bit for bit in bit_positions)
    base = [rng.getrandbits(32) for _ in range(n)]
    base[varying_word] &= ~varying_mask & ref.MASK
    width = len(bit_positions)
    denominator = 1 << width
    inputs = []
    native_outputs = []
    ref_outputs = []

    for assignment in range(denominator):
        state = base.copy()
        for variable, bit in enumerate(bit_positions):
            if (assignment >> variable) & 1:
                state[varying_word] |= 1 << bit
        got = native_prefix(lib, state, domain, stage_count)
        expected = ref.permute_prefix(state, domain, stage_count)
        if got != expected:
            raise AssertionError(("multistage native/reference mismatch", profile_bytes,
                                  domain_name, stage_count, label, assignment))
        inputs.append(state)
        native_outputs.append(got)
        ref_outputs.append(expected)

    differential = []
    for variable, input_bit in enumerate(bit_positions):
        hist = Counter()
        for assignment in range(denominator):
            partner = assignment ^ (1 << variable)
            delta = tuple(a ^ b for a, b in zip(native_outputs[assignment],
                                                native_outputs[partner]))
            hist[delta] += 1
        if sum(hist.values()) != denominator:
            raise AssertionError("differential histogram total mismatch")
        differential.append({
            "input_word": varying_word,
            "input_bit": input_bit,
            "denominator": denominator,
            "outcome_count": len(hist),
            "outcomes": [{"state_xor_le_hex": state_bytes(delta).hex(),
                          "count": count}
                         for delta, count in sorted(hist.items())],
        })

    walsh = []
    walsh_hist = Counter()
    max_abs_walsh = 0
    for variable, input_bit in enumerate(bit_positions):
        coefficients = []
        for output_word in range(min(8, n)):
            for output_bit in range(32):
                coefficient = 0
                for assignment in range(denominator):
                    x = state_bit(inputs[assignment], varying_word, input_bit)
                    y = state_bit(native_outputs[assignment], output_word, output_bit)
                    coefficient += 1 if x == y else -1
                coefficients.append(coefficient)
                walsh_hist[str(coefficient)] += 1
                max_abs_walsh = max(max_abs_walsh, abs(coefficient))
        walsh.append({"input_word": varying_word, "input_bit": input_bit,
                      "output_mask_order": "word 0..7, bit 0..31",
                      "denominator": denominator,
                      "walsh_numerators": coefficients})

    return {
        "profile_key_bytes": profile_bytes,
        "state_words": n,
        "domain": domain_name,
        "prefix_stage_count": stage_count,
        "consecutive_stages_ending_at": [stage_count - 2, stage_count - 1],
        "subspace": {
            "type": "uniform affine subspace of complete input states",
            "dimension_bits": width,
            "varying_word": varying_word,
            "varying_bit_positions": list(bit_positions),
            "fixed_base_state_words": base,
            "base_sha256": hashlib.sha256(state_bytes(base)).hexdigest(),
            "enumerated_points": denominator,
        },
        "differential_probabilities": differential,
        "restricted_walsh": {
            "meaning": "exact Walsh numerator over this finite affine subspace; denominator is 2^dimension_bits",
            "coefficient_count": len(walsh) * min(8, n) * 32,
            "maximum_absolute_numerator": max_abs_walsh,
            "maximum_absolute_correlation": max_abs_walsh / denominator,
            "numerator_histogram": dict(sorted(walsh_hist.items(), key=lambda x: int(x[0]))),
            "by_input_mask": walsh,
        },
        "native_and_reference_equal": True,
    }


def z3_rotate(x, amount):
    return (x << amount) | z3.LShR(x, z3.BitVecVal(32, 32) - amount)


def z3_two_stage(values, indices, n, domain, first_stage, depth):
    state = dict(values)
    for stage in (first_stage, first_stage + 1):
        dimension = ref.dimension(stage, depth, domain)
        mask = 1 << dimension
        for i in sorted(indices):
            if i & mask:
                continue
            j = i | mask
            if j not in state:
                raise AssertionError("selected subcube is not closed under the stage pairings")
            c = (domain + ref.GAMMA * (1 + n * stage + i)) & ref.MASK
            d = (domain + ref.GAMMA * (1 + n * stage + j)) & ref.MASK
            left = z3_cell(state[i], state[j], c)
            right = z3_cell(state[j], left, d)
            state[i], state[j] = left, right
    return state


def bounded_two_stage_smt(lib, profile_bytes, domain_name, domain, first_stage):
    n = max(16, 2 * (profile_bytes // 4))
    depth = n.bit_length() - 1
    d0 = ref.dimension(first_stage, depth, domain)
    d1 = ref.dimension(first_stage + 1, depth, domain)
    masks = (1 << d0, 1 << d1)
    indices = sorted({0, masks[0], masks[1], masks[0] | masks[1]})
    symbolic = {i: z3.BitVec(f"w_{profile_bytes}_{domain_name}_{first_stage}_{i}", 32)
                for i in indices}
    modified = dict(symbolic)
    modified[0] = modified[0] ^ z3.BitVecVal(0x80000000, 32)
    before = z3_two_stage(symbolic, indices, n, domain, first_stage, depth)
    after = z3_two_stage(modified, indices, n, domain, first_stage, depth)
    solver = z3.Solver()
    solver.set(timeout=TRAIL_TIMEOUT_MS)
    solver.add((before[0] ^ after[0]) == z3.BitVecVal(1, 32))
    for word in indices:
        if word != 0:
            solver.add((before[word] ^ after[word]) == z3.BitVecVal(0, 32))
    started = time.monotonic()
    result = solver.check()
    elapsed_ms = (time.monotonic() - started) * 1000.0
    record = {"profile_key_bytes": profile_bytes, "state_words": n,
              "domain": domain_name, "stage_indices": [first_stage, first_stage + 1],
              "dimensions": [d0, d1], "subcube_word_indices": indices,
              "input_difference": {"word": 0, "xor": "0x80000000"},
              "required_output_differences": {"word_0": "0x00000001",
                  "other_subcube_words": "0x00000000"},
              "timeout_ms": TRAIL_TIMEOUT_MS, "elapsed_ms": elapsed_ms,
              "status": str(result)}
    if result == z3.sat:
        state = [0] * n
        for word in indices:
            state[word] = solver.model().eval(symbolic[word], model_completion=True).as_long()
        changed = state.copy()
        changed[0] ^= 0x80000000
        c_result = native_window(lib, state, domain, first_stage, 2)
        c_changed = native_window(lib, changed, domain, first_stage, 2)
        py_result = ref.permute_window(state, domain, first_stage, 2)
        py_changed = ref.permute_window(changed, domain, first_stage, 2)
        if c_result != py_result or c_changed != py_changed:
            raise AssertionError("two-stage SMT witness disagrees with native/reference window")
        delta = [a ^ b for a, b in zip(c_result, c_changed)]
        if delta[0] != 1 or any(delta[i] != 0 for i in indices if i != 0):
            raise AssertionError("SMT two-stage target was not reproduced")
        record["witness_input_words"] = {str(i): state[i] for i in indices}
        record["native_verified"] = True
        record["reference_verified"] = True
    return record


def z3_le_word(bytes_le):
    parts = [x if isinstance(x, z3.BitVecRef) else z3.BitVecVal(x, 8)
             for x in bytes_le]
    return z3.Concat(parts[3], parts[2], parts[1], parts[0])


def z3_full_permute(state, domain):
    s = list(state)
    n = len(s)
    depth = n.bit_length() - 1
    for stage in range(2 * depth):
        dimension = ref.dimension(stage, depth, domain)
        mask = 1 << dimension
        for i in range(n):
            if i & mask:
                continue
            j = i | mask
            c = (domain + ref.GAMMA * (1 + n * stage + i)) & ref.MASK
            d = (domain + ref.GAMMA * (1 + n * stage + j)) & ref.MASK
            s[i] = z3_cell(s[i], s[j], c)
            s[j] = z3_cell(s[j], s[i], d)
    return s


def z3_context_state(key, context, context_len, symbolic_context_byte=None,
                     symbolic_context_word=None, symbolic_key_byte=None):
    key_len = len(key)
    n = max(16, 2 * (key_len // 4))
    key_words = key_len // 4
    state = [z3.BitVecVal((ref.GAMMA * (i + 1)) & ref.MASK, 32) for i in range(n)]
    for word in range(key_words):
        kb = list(key[word * 4:word * 4 + 4])
        if word == 0 and symbolic_key_byte is not None:
            kb[0] = symbolic_key_byte
        state[word] = state[word] ^ z3_le_word(kb)
    state[n - 1] = state[n - 1] ^ z3.BitVecVal(key_len, 32)
    state[n - 2] = state[n - 2] ^ z3.BitVecVal(context_len, 32)
    state = z3_full_permute(state, ref.DOMAINS["INIT"])

    def context_byte(index):
        if symbolic_context_byte is not None and index == 0:
            return symbolic_context_byte
        return context[index]

    complete_blocks = context_len // 32
    for block_index in range(complete_blocks):
        start = 32 * block_index
        for word in range(8):
            index = start + 4 * word
            if block_index == 0 and word == 0 and symbolic_context_word is not None:
                value = symbolic_context_word
            else:
                value = z3_le_word([context_byte(index + j) for j in range(4)])
            state[word] = state[word] ^ value
        state = z3_full_permute(state, ref.DOMAINS["DATA"])

    offset = complete_blocks * 32
    remaining = context_len - offset
    final = [context_byte(i + offset) for i in range(remaining)] + [0x80]
    final += [0] * (32 - len(final))
    for word in range(8):
        state[word] = state[word] ^ z3_le_word(final[word * 4:word * 4 + 4])
    return z3_full_permute(state, ref.DOMAINS["FINAL"])


def native_candidate_state(lib, key, context):
    return native_state(lib, key, context)


def model_relation_query(lib, profile_bytes, relation, context_len,
                         symbolic_width, timeout_ms):
    key = bytes((i * 37 + profile_bytes * 11 + 5) & 0xFF for i in range(profile_bytes))
    context = bytes((i * 19 + profile_bytes + 3) & 0xFF for i in range(context_len))
    baseline = native_candidate_state(lib, key, context)
    target = baseline.copy()
    if relation == "counter_translation_one":
        target[-2] ^= 1
    solver = z3.Solver()
    solver.set(timeout=timeout_ms)
    if relation == "context_byte_counter_translation_one":
        symbol = z3.BitVec(f"reach_ctx8_{profile_bytes}", 8)
        candidate = z3_context_state(key, context, context_len,
                                     symbolic_context_byte=symbol)
        solver.add(symbol != z3.BitVecVal(context[0], 8))
    elif relation == "context_word_counter_translation_one":
        symbol = z3.BitVec(f"reach_ctx32_{profile_bytes}", 32)
        candidate = z3_context_state(key, context, context_len,
                                     symbolic_context_word=symbol)
        solver.add(symbol != z3.BitVecVal(int.from_bytes(context[:4], "little"), 32))
    elif relation == "key_byte_counter_translation_one":
        symbol = z3.BitVec(f"reach_key8_{profile_bytes}", 8)
        candidate = z3_context_state(key, context, context_len,
                                     symbolic_key_byte=symbol)
        solver.add(symbol != z3.BitVecVal(key[0], 8))
    else:
        raise ValueError(relation)
    solver.add(*[candidate[i] == z3.BitVecVal(target[i], 32)
                 for i in range(len(target))])
    started = time.monotonic()
    result = solver.check()
    elapsed_ms = (time.monotonic() - started) * 1000.0
    item = {"profile_key_bytes": profile_bytes, "state_words": len(target),
            "context_len": context_len, "relation": relation,
            "symbolic_domain_bits": symbolic_width,
            "target_counter": 1 if "counter_translation" in relation else None,
            "timeout_ms": timeout_ms, "elapsed_ms": elapsed_ms,
            "status": str(result),
            "interpretation": "restricted input-domain result; not an unrestricted reachability proof"}
    if result == z3.sat:
        model = solver.model()
        concrete_key = bytearray(key)
        concrete_context = bytearray(context)
        value = model.eval(symbol, model_completion=True).as_long()
        if relation == "context_byte_counter_translation_one":
            concrete_context[0] = value
        elif relation == "context_word_counter_translation_one":
            concrete_context[:4] = value.to_bytes(4, "little")
        else:
            concrete_key[0] = value
        c_state = native_candidate_state(lib, bytes(concrete_key), bytes(concrete_context))
        py_state = ref.bind_context(ref.initialize(bytes(concrete_key), len(concrete_context)),
                                    bytes(concrete_context))
        if c_state != py_state or c_state != target:
            raise AssertionError("SAT reachability witness failed native/reference verification")
        item["witness_key_hex"] = bytes(concrete_key).hex()
        item["witness_context_hex"] = bytes(concrete_context).hex()
        item["native_verified"] = True
        item["reference_verified"] = True
    return item


def write_gzip_json(path, value):
    payload = (json.dumps(value, separators=(",", ":"), ensure_ascii=True) + "\n").encode()
    with path.open("wb") as raw:
        with gzip.GzipFile(fileobj=raw, mode="wb", mtime=0, compresslevel=9) as stream:
            stream.write(payload)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--adapter", required=True, type=Path)
    parser.add_argument("--evidence-dir", required=True, type=Path)
    args = parser.parse_args()
    lib = load_adapter(args.adapter)
    lib.mutavex_test_permute_window.argtypes = [ctypes.POINTER(ctypes.c_uint32),
        ctypes.c_size_t, ctypes.c_uint32, ctypes.c_uint, ctypes.c_uint]
    lib.mutavex_test_permute_window.restype = ctypes.c_int
    rng = random.Random(SEED)
    campaigns = []
    width4_count = 0
    width8_count = 0
    exact_diff_cases = 0
    total_walsh = 0
    for profile_bytes in PROFILES:
        n = max(16, 2 * (profile_bytes // 4))
        depth = n.bit_length() - 1
        for domain_name, domain in DOMAIN_ITEMS:
            for stage_count in range(1, 2 * depth + 1):
                campaigns.append(exact_campaign(lib, rng, profile_bytes, domain_name,
                    domain, stage_count, SMALL_BITS, "all_profiles_all_stage_endpoints"))
                width4_count += 1
                exact_diff_cases += 4 * (1 << len(SMALL_BITS))
                total_walsh += 4 * 8 * 32
            checkpoints = sorted({2, depth, 2 * depth})
            for stage_count in checkpoints:
                campaigns.append(exact_campaign(lib, rng, profile_bytes, domain_name,
                    domain, stage_count, LARGE_BITS, "expanded_checkpoint_subspace"))
                width8_count += 1
                exact_diff_cases += 8 * (1 << len(LARGE_BITS))
                total_walsh += 8 * 8 * 32

    trail_queries = []
    for profile_bytes in PROFILES:
        n = max(16, 2 * (profile_bytes // 4))
        depth = n.bit_length() - 1
        checkpoints = sorted({0, max(0, depth - 1), 2 * depth - 2})
        for domain_name, domain in DOMAIN_ITEMS:
            for first_stage in checkpoints:
                trail_queries.append(bounded_two_stage_smt(lib, profile_bytes,
                    domain_name, domain, first_stage))

    reachability = []
    for profile_bytes in PROFILES:
        reachability.append(model_relation_query(lib, profile_bytes,
            "context_byte_counter_translation_one", 1, 8, REACHABILITY_TIMEOUT_MS))
    reachability.append(model_relation_query(lib, 256,
        "context_word_counter_translation_one", 32, 32, REACHABILITY_TIMEOUT_MS))
    reachability.append(model_relation_query(lib, 16,
        "key_byte_counter_translation_one", 1, 8, REACHABILITY_TIMEOUT_MS))

    result_counts = Counter(row["status"] for row in trail_queries)
    reach_counts = Counter(row["status"] for row in reachability)
    output = {
        "seed": hex(SEED),
        "definitions": {
            "differential_probability": "count / 2^subspace_dimension for complete output-state XOR patterns",
            "walsh_correlation": "exact integer W / denominator over enumerated affine subspace; only first eight output words are used as beta masks",
            "subspace_widths": [4, 8],
            "width4_varying_bit_positions": list(SMALL_BITS),
            "width8_varying_bit_positions": list(LARGE_BITS),
            "solver_trail_query_limit_ms": TRAIL_TIMEOUT_MS,
            "solver_reachability_query_limit_ms": REACHABILITY_TIMEOUT_MS,
            "solver_trail_pattern": "MSB flip at subcube word 0; after the two named stages require XOR 1 at word 0 and zero at other subcube words",
        },
        "search_coverage": {
            "profiles": list(PROFILES), "domains": [name for name, _ in DOMAIN_ITEMS],
            "width4_campaigns": width4_count, "width8_checkpoint_campaigns": width8_count,
            "prefix_depths_all_consecutive_endpoints": True,
            "width8_checkpoints": "stage counts 2, D, and 2D (deduplicated)",
            "exact_differential_comparisons": exact_diff_cases,
            "exact_restricted_walsh_coefficients": total_walsh,
        },
        "campaigns": campaigns,
        "two_stage_solver_queries": trail_queries,
        "two_stage_solver_status_counts": dict(result_counts),
    }
    args.evidence_dir.mkdir(parents=True, exist_ok=True)
    write_gzip_json(args.evidence_dir / "multistage_exact.json.gz", output)

    reach_output = {
        "model": "exact 32-bit Z3 model of key injection, INIT, binary context block absorption, final padding, DATA when context length is 32, FINAL, and target counter-injection relation",
        "target": "candidate valid context-bound state equals fixed valid state XOR J(1)",
        "budgets": {"timeout_ms_per_query": REACHABILITY_TIMEOUT_MS,
                    "profiles": list(PROFILES), "context_variable_domains": ["one context byte", "one context word at the largest profile"],
                    "additional_key_domain": "one key byte at the smallest profile"},
        "results": reachability,
        "status_counts": dict(reach_counts),
        "limitations": "SAT witnesses are checked by production C and the Python reference. UNSAT applies only to the listed restricted key/context domain. UNKNOWN is inconclusive; these queries do not establish unrestricted reachability or security.",
    }
    (args.evidence_dir / "reachability_queries.json").write_text(
        json.dumps(reach_output, indent=2) + "\n", encoding="utf-8")
    print(json.dumps({"width4_campaigns": width4_count,
                      "width8_campaigns": width8_count,
                      "exact_differential_comparisons": exact_diff_cases,
                      "exact_restricted_walsh_coefficients": total_walsh,
                      "two_stage_solver_statuses": dict(result_counts),
                      "reachability_statuses": dict(reach_counts)}, indent=2))


if __name__ == "__main__":
    main()

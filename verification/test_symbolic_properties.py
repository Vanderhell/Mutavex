"""Exact test-only Z3 bit-vector model and bounded Mutavex final construction recovery checks."""
import argparse
import ctypes
import json
import multiprocessing
import random
import statistics
import time
from pathlib import Path

import z3

import reference as ref

MASK = 0xFFFFFFFF
SEED = 0xE10A2026
PROFILES = (16, 32, 64, 128, 256)
WIDTHS = (16, 32, 64, 128)
CONTEXT_LENGTHS = (0, 8, 24, 32)


def bv(value):
    return z3.BitVecVal(value & MASK, 32)


def rol_bv(value, count):
    left = z3.ZeroExt(27, z3.Extract(4, 0, count))
    right = bv(0) - left
    right = right & bv(31)
    return (value << left) | z3.LShR(value, right)


def cell_bv(a, b, c, fold=False):
    u = (b ^ c) * bv(ref.MUL)
    v = u ^ z3.LShR(u, bv(16))
    r = v & bv(31)
    q = z3.LShR(v, bv(6)) & bv(31)
    m = z3.SignExt(31, z3.Extract(5, 5, v))
    d = rol_bv(v + c, q) ^ b
    z = (a + (d & ~m)) ^ (d & m)
    result = rol_bv(z, r)
    return z3.simplify(result) if fold else result


def dim_out(stage, depth, domain):
    if domain == ref.DOMAINS["OUT"]:
        return stage if stage < depth else stage - depth
    return stage if stage < depth else 2 * depth - 1 - stage


def permute_bv(state, domain, fold=False):
    s = list(state)
    n = len(s)
    depth = n.bit_length() - 1
    for stage in range(2 * depth):
        dimension = dim_out(stage, depth, domain)
        mask = 1 << dimension
        for i in range(n):
            if i & mask:
                continue
            j = i | mask
            c = bv(domain + ref.GAMMA * (1 + n * stage + i))
            d = bv(domain + ref.GAMMA * (1 + n * stage + j))
            s[i] = cell_bv(s[i], s[j], c, fold)
            s[j] = cell_bv(s[j], s[i], d, fold)
    return s


def key_word(key_bv, index):
    return z3.Extract(index * 32 + 31, index * 32, key_bv)


def initialize_bv(key_bv, key_len, context_len, fold=False):
    kwords = key_len // 4
    n = max(16, 2 * kwords)
    state = [bv(ref.GAMMA * (i + 1)) for i in range(n)]
    for i in range(kwords):
        state[i] = state[i] ^ key_word(key_bv, i)
    state[n - 1] = state[n - 1] ^ bv(key_len)
    state[n - 2] = state[n - 2] ^ bv(context_len)
    return permute_bv(state, ref.DOMAINS["INIT"], fold)


def absorb_bv(state, context, fold=False):
    s = list(state)
    offset = 0
    while len(context) - offset >= 32:
        block = context[offset:offset + 32]
        for i in range(8):
            s[i] = s[i] ^ bv(int.from_bytes(block[4*i:4*i+4], "little"))
        s = permute_bv(s, ref.DOMAINS["DATA"], fold)
        offset += 32
    tail = context[offset:]
    final = tail + b"\x80" + bytes(31 - len(tail))
    for i in range(8):
        s[i] = s[i] ^ bv(int.from_bytes(final[4*i:4*i+4], "little"))
    return permute_bv(s, ref.DOMAINS["FINAL"], fold)


def output_block_bv(state, index, fold=False):
    s = list(state)
    s[-2] = s[-2] ^ bv(index)
    s[-1] = s[-1] ^ bv(index >> 32)
    result = permute_bv(s, ref.DOMAINS["OUT"], fold)
    return result[:8]


def derive_bv(key_bv, key_len, context, output_len, fold=False):
    state = initialize_bv(key_bv, key_len, len(context), fold)
    state = absorb_bv(state, context, fold)
    out = bytearray() if fold else []
    for index in range((output_len + 31) // 32):
        words = output_block_bv(state, index, fold)
        take = min(32, output_len - len(out))
        for byte_index in range(take):
            word = words[byte_index >> 2]
            shift = (byte_index & 3) * 8
            byte = z3.Extract(shift + 7, shift, word)
            if fold:
                out.append(_bv_u32(byte))
            else:
                out.append(byte)
    return bytes(out) if fold else out


def _bv_u32(value):
    value = z3.simplify(value)
    if not z3.is_bv_value(value):
        raise AssertionError("concrete symbolic model did not reduce to a numeral")
    return value.as_long()


def concrete_key(key):
    return z3.BitVecVal(int.from_bytes(key, "little"), len(key) * 8)


def eval_bv(expr, variables=(), values=()):
    return eval_bvs((expr,), variables, values)[0]


def eval_bvs(expressions, variables=(), values=()):
    if not expressions:
        return ()
    substitutions = tuple((variable, z3.BitVecVal(value, variable.size()))
                         for variable, value in zip(variables, values))
    combined = expressions[0] if len(expressions) == 1 else z3.Concat(*expressions)
    value = z3.simplify(z3.substitute(combined, *substitutions)).as_long()
    width = expressions[0].size()
    mask = (1 << width) - 1
    count = len(expressions)
    return tuple((value >> ((count - 1 - index) * width)) & mask
                 for index in range(count))


def eval_bytes(expressions, variable, key):
    value = int.from_bytes(key, "little")
    return bytes(eval_bvs(expressions, (variable,), (value,)))


def verify_model():
    rng = random.Random(SEED)
    cell_count = 0
    a_sym, b_sym, c_sym = z3.BitVecs("symbolic_a symbolic_b symbolic_c", 32)
    cell_expr = cell_bv(a_sym, b_sym, c_sym)
    for _ in range(1000):
        a, b, c = (rng.getrandbits(32) for _ in range(3))
        got = eval_bv(cell_expr, (a_sym, b_sym, c_sym), (a, b, c))
        if got != ref.cell(a, b, c):
            raise AssertionError(("cell", a, b, c, ref.cell(a, b, c), got))
        cell_count += 1

    permutation_count = 0
    for n in WIDTHS:
        for domain in ref.DOMAINS.values():
            state_vars = z3.BitVecs(f"symbolic_s_{n}_{domain}_0 " +
                                    " ".join(f"symbolic_s_{n}_{domain}_{i}"
                                             for i in range(1, n)), 32)
            state_expr = permute_bv(state_vars, domain)
            for case in range(100):
                state = [rng.getrandbits(32) for _ in range(n)]
                got = eval_bvs(state_expr, state_vars, state)
                expected = ref.permute(state, domain)
                if list(got) != expected:
                    raise AssertionError(("permutation", n, domain, case, expected, got))
                permutation_count += 1

    derivation_count = 0
    context_choices = (b"", bytes(range(8)), bytes((i * 13) & 255 for i in range(24)),
                       bytes((i * 29) & 255 for i in range(32)))
    output_lengths = (0, 1, 16, 32, 33, 64, 136)
    for key_len in PROFILES:
        key_var = z3.BitVec(f"symbolic_derivation_key_{key_len}", key_len * 8)
        for context_index, context in enumerate(context_choices):
            expressions = derive_bv(key_var, key_len, context, 136)
            for case in range(context_index, 100, len(context_choices)):
                key = bytes(rng.getrandbits(8) for _ in range(key_len))
                output_len = output_lengths[(case // len(context_choices)) % len(output_lengths)]
                got = eval_bytes(expressions[:output_len], key_var, key)
                expected = ref.derive(key, context, output_len)
                if got != expected:
                    raise AssertionError(("derivation", key_len, context.hex(), output_len,
                                          expected.hex(), got.hex()))
                derivation_count += 1

    vector_path = (Path(__file__).parent.parent / "tests" / "vectors.json")
    vectors = json.loads(vector_path.read_text(encoding="utf-8"))["fixtures"]
    vector_count = 0
    vector_block_count = 0
    for vector in vectors:
        key = bytes.fromhex(vector["key_hex"])
        context = bytes.fromhex(vector["context_hex"])
        expected = bytes.fromhex(vector["output_136_hex"])
        key_var = z3.BitVec(f"symbolic_vector_key_{vector_count}", len(key) * 8)
        expressions = derive_bv(key_var, len(key), context, len(expected))
        got = eval_bytes(expressions, key_var, key)
        if got != expected or ref.derive(key, context, len(expected)) != expected:
            raise AssertionError(("frozen-vector", len(key), context.hex(), expected.hex(), got.hex()))
        state_expr = absorb_bv(initialize_bv(key_var, len(key), len(context)), context)
        concrete_state = ref.bind_context(ref.initialize(key, len(context)), context)
        for block in vector["blocks"]:
            index = int(block["index"], 16)
            words = output_block_bv(state_expr, index)
            byte_exprs = [z3.Extract((i & 3) * 8 + 7, (i & 3) * 8,
                                     words[i >> 2]) for i in range(32)]
            block_output = eval_bytes(byte_exprs, key_var, key)
            block_expected = bytes.fromhex(block["output_hex"])
            if (block_output != block_expected or
                    ref.output_block(concrete_state, index) != block_expected):
                raise AssertionError(("frozen-output-block", len(key), context.hex(),
                                      index, block_expected.hex(), block_output.hex()))
            vector_block_count += 1
        vector_count += 1
    return {"seed": SEED, "cell_cases": cell_count, "permutation_cases": permutation_count,
            "derivation_cases": derivation_count, "frozen_vectors": vector_count,
            "frozen_output_blocks": vector_block_count}


def symbolic_key(width_unknown, fixed_key):
    full = z3.BitVec("mutavex_symbolic_key", 128)
    if width_unknown == 128:
        return full, []
    unknown_mask = (1 << width_unknown) - 1
    fixed_mask = ((1 << 128) - 1) ^ unknown_mask
    fixed_value = int.from_bytes(fixed_key, "little") & fixed_mask
    return full, [(full & z3.BitVecVal(fixed_mask, 128)) == z3.BitVecVal(fixed_value, 128)]


def _solve_case_inner(width_unknown, known_contexts, known_outputs, original_key):
    key_expr, fixed_constraints = symbolic_key(width_unknown, original_key)
    solver = z3.Solver()
    # Keep Z3's cooperative timeout conservative; the parent process also
    # enforces a strict 30-second wall ceiling for model construction and query.
    solver.set(timeout=8000)
    solver.add(*fixed_constraints)
    for context, output in zip(known_contexts, known_outputs):
        symbolic_output = derive_bv(key_expr, 16, context, 32, False)
        for offset in range(0, 32, 4):
            observed = int.from_bytes(output[offset:offset + 4], "little")
            model_word = z3.Concat(*reversed([z3.Extract(7, 0, symbolic_output[i])
                                             for i in range(offset, offset + 4)]))
            solver.add(model_word == z3.BitVecVal(observed, 32))
    start = time.perf_counter()
    result = solver.check()
    elapsed = time.perf_counter() - start
    entry = {"unknown_bits": width_unknown, "outputs": len(known_outputs),
             "status": str(result), "solver_seconds": elapsed,
             "timeout_ms": 8000, "seed": SEED}
    if result == z3.sat:
        model = solver.model()
        candidate_value = model.eval(key_expr, model_completion=True).as_long()
        candidate = candidate_value.to_bytes(16, "little")
        matches = [ref.derive(candidate, context, 32) == output
                   for context, output in zip(known_contexts, known_outputs)]
        if not all(matches):
            raise AssertionError(("solver-candidate-failed-reference", entry, matches,
                                  candidate.hex()))
        entry.update({"candidate_key": candidate.hex(), "verified_outputs": len(matches),
                      "matches_original": candidate == original_key,
                      "alternative_matching_key": candidate != original_key})
    elif result == z3.unsat:
        model_outputs = [derive_bv(concrete_key(original_key), 16, context, 32, True)
                         for context in known_contexts]
        if any(value != output for value, output in zip(model_outputs, known_outputs)):
            raise AssertionError(("unsat-original-model-defect", entry))
        entry["original_key_satisfies_model"] = True
    else:
        entry["reason_unknown"] = solver.reason_unknown()
    return entry


def _solve_worker(connection, width_unknown, known_contexts, known_outputs, original_key):
    try:
        connection.send(_solve_case_inner(width_unknown, known_contexts,
                                          known_outputs, original_key))
    except BaseException as error:
        connection.send({"status": "worker_error", "error": repr(error),
                         "unknown_bits": width_unknown,
                         "outputs": len(known_outputs)})
    finally:
        connection.close()


def solve_case(width_unknown, known_contexts, known_outputs, original_key):
    # Z3's timeout is cooperative and can overshoot. Enforce the requested hard
    # wall limit by isolating each query in a child process.
    ctx = multiprocessing.get_context("spawn")
    parent, child = ctx.Pipe(duplex=False)
    process = ctx.Process(target=_solve_worker,
                          args=(child, width_unknown, known_contexts,
                                known_outputs, original_key))
    start = time.perf_counter()
    process.start()
    child.close()
    process.join(30.0)
    elapsed = time.perf_counter() - start
    if process.is_alive():
        process.terminate()
        process.join()
        parent.close()
        return {"unknown_bits": width_unknown, "outputs": len(known_outputs),
                "status": "unknown", "reason_unknown": "external 30-second wall timeout",
                "solver_seconds": min(elapsed, 30.0), "timeout_ms": 30000,
                "seed": SEED}
    if parent.poll():
        result = parent.recv()
        parent.close()
        result["process_wall_seconds"] = elapsed
        return result
    parent.close()
    return {"unknown_bits": width_unknown, "outputs": len(known_outputs),
            "status": "unknown", "reason_unknown": f"solver child exited {process.exitcode}",
            "solver_seconds": elapsed, "timeout_ms": 30000, "seed": SEED}


def load_optimized(path):
    lib = ctypes.CDLL(str(path))
    u8p = ctypes.POINTER(ctypes.c_uint8)
    lib.mutavex_derive.argtypes = [u8p, ctypes.c_size_t, u8p, ctypes.c_size_t,
                                   u8p, ctypes.c_size_t]
    lib.mutavex_derive.restype = ctypes.c_bool
    return lib


def c_derive(lib, key, context):
    key_buf = (ctypes.c_uint8 * len(key)).from_buffer_copy(key)
    ctx_buf = (ctypes.c_uint8 * max(1, len(context))).from_buffer_copy(context or b"\0")
    out = (ctypes.c_uint8 * 32)()
    if not lib.mutavex_derive(key_buf, len(key), ctx_buf, len(context), out, 32):
        raise AssertionError("optimized implementation rejected valid exhaustive input")
    return bytes(out)


def exhaustive_control(lib, width_unknown, original_key, contexts, outputs):
    start = time.perf_counter()
    matches_first = []
    fixed = bytearray(original_key)
    unknown_bytes = (width_unknown + 7) // 8
    for candidate_value in range(1 << width_unknown):
        candidate = bytearray(fixed)
        candidate[:unknown_bytes] = candidate_value.to_bytes(unknown_bytes, "little")
        candidate = bytes(candidate)
        if c_derive(lib, candidate, contexts[0]) == outputs[0]:
            matches_first.append(candidate)
    full_matches = [key for key in matches_first
                    if all(c_derive(lib, key, context) == output
                           for context, output in zip(contexts, outputs))]
    elapsed = time.perf_counter() - start
    return {"unknown_bits": width_unknown, "outputs": len(outputs),
            "examined_keys": 1 << width_unknown,
            "one_output_matches": len(matches_first),
            "matching_keys": len(full_matches), "elapsed_seconds": elapsed,
            "original_key_present": original_key in full_matches,
            "original_key_recovered": full_matches == [original_key],
            "alternative_matching_keys": [key.hex() for key in full_matches
                                           if key != original_key]}


def recover(library_path):
    rng = random.Random(SEED ^ 0x10)
    original = bytes(rng.getrandbits(8) for _ in range(16))
    contexts = []
    for length in CONTEXT_LENGTHS:
        context = bytes(rng.getrandbits(8) for _ in range(length))
        if length:
            context = bytes((value if i % 3 else 0) for i, value in enumerate(context))
        contexts.append(context)
    outputs = [ref.derive(original, context, 32) for context in contexts]
    lib = load_optimized(library_path)
    for context, expected in zip(contexts, outputs):
        if c_derive(lib, original, context) != expected:
            raise AssertionError("implementation disagrees with the independent reference")

    symbolic_results = []
    exhaustive_results = []
    for width in (8, 16, 128):
        for count in (1, 2, 4):
            symbolic_results.append(solve_case(width, contexts[:count], outputs[:count], original))
        if width in (8, 16):
            for count in (1, 2, 4):
                exhaustive_results.append(exhaustive_control(
                    lib, width, original, contexts[:count], outputs[:count]))
    return {"seed": SEED ^ 0x10, "key_profile_bytes": 16,
            "context_lengths": [len(x) for x in contexts],
            "symbolic_queries": symbolic_results,
            "exhaustive_controls": exhaustive_results}


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--phase", choices=("verify", "recover"), required=True)
    parser.add_argument("--evidence-dir", type=Path, required=True)
    parser.add_argument("--optimized-library", type=Path)
    args = parser.parse_args()
    args.evidence_dir.mkdir(parents=True, exist_ok=True)
    if args.phase == "verify":
        result = {"symbolic_model": verify_model()}
    else:
        if args.optimized_library is None:
            parser.error("--optimized-library is required for recovery experiments")
        result = {"key_recovery": recover(args.optimized_library)}
    path = args.evidence_dir / f"symbolic-{args.phase}.json"
    path.write_text(json.dumps(result, indent=2, sort_keys=True) + "\n", encoding="utf-8")
    print(json.dumps(result, sort_keys=True))
    print(f"symbolic_EVIDENCE {path}")


if __name__ == "__main__":
    main()

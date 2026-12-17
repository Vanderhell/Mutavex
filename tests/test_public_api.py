"""Public API contract, buffer-safety, determinism, and independent-call checks."""
import ctypes
import random
import sys
from concurrent.futures import ThreadPoolExecutor

U8P = ctypes.POINTER(ctypes.c_uint8)
PROFILES = (16, 32, 64, 128, 256)
SEED = 0xA91C0DE1


def as_array(data):
    return (ctypes.c_uint8 * max(1, len(data))).from_buffer_copy(data or b"\0")


def derive(lib, key, context, length):
    out = (ctypes.c_uint8 * max(1, length))()
    ok = lib.mutavex_derive(as_array(key), len(key),
                            as_array(context) if context else None, len(context),
                            out if length else None, length)
    if not ok:
        raise AssertionError(("valid_call_rejected", len(key), len(context), length))
    return bytes(out[:length])


def main(path):
    lib = ctypes.CDLL(path)
    lib.mutavex_derive.argtypes = [U8P, ctypes.c_size_t, U8P, ctypes.c_size_t, U8P, ctypes.c_size_t]
    lib.mutavex_derive.restype = ctypes.c_bool
    rng = random.Random(SEED)

    for n in PROFILES:
        key = bytes(rng.getrandbits(8) for _ in range(n))
        context = bytes(rng.getrandbits(8) for _ in range(65))
        key_before, context_before = key[:], context[:]
        expected = derive(lib, key, context, 256)
        for length in range(257):
            raw = (ctypes.c_uint8 * (length + 2))(*([0xA5] * (length + 2)))
            key_buf, ctx_buf = as_array(key), as_array(context)
            out_ptr = ctypes.cast(ctypes.byref(raw, 1), U8P) if length else None
            if not lib.mutavex_derive(key_buf, n, as_array(context), len(context), out_ptr, length):
                raise AssertionError(("unaligned_call_rejected", n, length))
            if raw[0] != 0xA5 or raw[length + 1] != 0xA5:
                raise AssertionError(("guard_corrupted", n, length))
            if bytes(raw[1:length + 1]) != expected[:length]:
                raise AssertionError(("prefix_mismatch", n, length, SEED))
            if bytes(key_buf) != key_before or bytes(ctx_buf) != context_before:
                raise AssertionError(("input_modified", n, length))
        if derive(lib, key, context, 256) != expected:
            raise AssertionError(("repeat_mismatch", n, SEED))

    sentinel = bytes([0x6D] * 40)
    for key, key_len, context, context_len, out_len in (
        (None, 16, None, 0, 32), (as_array(bytes(16)), 16, None, 1, 32),
        (as_array(bytes(17)), 17, None, 0, 32),
        (as_array(bytes(16)), 16, as_array(b"x"), 0x100000000, 32),
    ):
        out = as_array(sentinel)
        accepted = lib.mutavex_derive(key, key_len, context, context_len, out, out_len)
        if accepted or bytes(out) != sentinel:
            raise AssertionError(("invalid_input_or_output_preservation", key_len, context_len, out_len))
    if not lib.mutavex_derive(as_array(bytes(16)), 16, None, 0, None, 0):
        raise AssertionError(("zero_output_noop_rejected",))
    if lib.mutavex_derive(as_array(bytes(16)), 16, None, 0, None, 1):
        raise AssertionError(("null_output_accepted_for_positive_length",))

    jobs = []
    for profile in PROFILES:
        key = bytes((i * 37 + profile) & 255 for i in range(profile))
        context = b"parallel\0binary" + bytes([profile & 255])
        expected = derive(lib, key, context, 32)
        jobs.append((key, context, expected))
    def worker(item):
        key, context, expected = item
        for _ in range(1000):
            if derive(lib, key, context, 32) != expected:
                raise AssertionError(("concurrent_result_mismatch", len(key), SEED))
        return 1000
    with ThreadPoolExecutor(max_workers=8) as pool:
        counts = list(pool.map(worker, [jobs[i % len(jobs)] for i in range(8)]))
    if sum(counts) != 8000:
        raise AssertionError(("concurrency_count", sum(counts)))
    print("public_api PASS profiles=5 prefix_lengths=257 threads=8 calls=8000 seed=0x%08X" % SEED)


if __name__ == "__main__":
    main(sys.argv[1])

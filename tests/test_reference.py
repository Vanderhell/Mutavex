import ctypes, json, random
from pathlib import Path
import sys
sys.path.insert(0,str(Path(__file__).resolve().parents[1]/"verification"))
import reference

def main():
    paths=sys.argv[1:]
    if not paths: raise SystemExit("usage: test_reference.py library [additional-libraries ...]")
    for path in paths:
        run_library(path)

def run_library(path):
    lib=ctypes.CDLL(path); u8p=ctypes.POINTER(ctypes.c_uint8)
    fn=lib.mutavex_derive; fn.argtypes=[u8p,ctypes.c_size_t,u8p,ctypes.c_size_t,u8p,ctypes.c_size_t]; fn.restype=ctypes.c_bool
    def run(k,c,n):
        ka=(ctypes.c_uint8*len(k)).from_buffer_copy(k); ca=(ctypes.c_uint8*max(1,len(c))).from_buffer_copy(c or b"\0"); oa=(ctypes.c_uint8*max(1,n))()
        if not fn(ka,len(k),ca if c else None,len(c),oa if n else None,n): raise AssertionError("valid public call rejected")
        return bytes(oa[:n])
    vectors=json.loads((Path(__file__).with_name("vectors.json")).read_text())['fixtures']
    for v in vectors:
        k=bytes.fromhex(v['key_hex']); c=bytes.fromhex(v['context_hex']); expected=bytes.fromhex(v['output_136_hex'])
        if run(k,c,len(expected))!=expected or reference.derive(k,c,len(expected))!=expected: raise AssertionError("frozen vector mismatch")
        s=reference.bind_context(reference.initialize(k,len(c)),c)
        for block in v['blocks']:
            index=int(block['index'],16); got=run(k,c,32) if index==0 else reference.output_block(s,index)
            if got!=bytes.fromhex(block['output_hex']): raise AssertionError(("addressed block",index))
    rng=random.Random(0xD3A17E)
    contexts=(b"",bytes(range(1)),bytes(range(31)),bytes(range(32)),bytes(range(33)),bytes((i*29)&255 for i in range(136)))
    for _ in range(1000):
        kl=rng.choice((16,32,64,128,256)); k=rng.randbytes(kl); c=rng.choice(contexts); n=rng.randrange(0,513)
        got=run(k,c,n); expected=reference.derive(k,c,n)
        if got!=expected: raise AssertionError(("random differential",kl,len(c),n))
        if n>0 and run(k,c,n+32)[:n]!=got: raise AssertionError("prefix mismatch")
    print(f"{path}: frozen fixtures and 1000 deterministic randomized derivations passed")
if __name__=="__main__": main()

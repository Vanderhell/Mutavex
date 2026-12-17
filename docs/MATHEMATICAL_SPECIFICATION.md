# Mathematical specification

All words are unsigned 32-bit integers. Addition, subtraction and multiplication are modulo 2^32. Serialization is explicitly little-endian. `ROL(x,r)` masks `r` to five bits and uses `ROR(x,r)=ROL(x,-r)`; no shift by 32 is executed.

```text
GAMMA = 0x9E3779B9
MUL   = 0x9E3779B1
INIT  = 0x494E4954
DATA  = 0x44415441
FINAL = 0x46494E4C
OUT   = 0x4F555450
```

## Adaptive cell

```text
M(a,b,c):
    u = U32((b XOR c) * MUL)
    v = u XOR (u >> 16)
    r = v AND 31
    q = (v >> 6) AND 31
    m = U32(0 - ((v >> 5) AND 1))
    d = ROL(U32(v + c), q) XOR b
    z = U32(a + (d AND NOT m))
    z = z XOR (d AND m)
    return ROL(z, r)
```

For fixed `b,c`, the cell is bijective in `a`; an inverse exists in verification code only.

## State, dimensions, and propagation

For key length `key_len`, `KWORDS=key_len/4`, `N=max(16,2*KWORDS)`, and `D=log2(N)`. The state width is 16, 16, 32, 64, or 128 words for keys of 16, 32, 64, 128, or 256 bytes, respectively.

For stage `s`, non-output domains use dimension `s` when `s<D`, else `2D-1-s`. The output domain uses `s` when `s<D`, else `s-D`. Each permutation has exactly `2D` stages. For each stage pair with `m=1<<dimension`, pair indices are `i` and `j=i OR m`, for each `i` whose dimension bit is zero. Constants are `c=U32(domain+GAMMA*(1+N*s+i))` and `e=U32(domain+GAMMA*(1+N*s+j))`. Update in this order: `S[i]=M(S[i],S[j],c)`, then `S[j]=M(S[j],S[i],e)` using the updated lower word.

## Key and context binding

Initialize `S[i]=U32(GAMMA*(i+1))`, XOR every little-endian key word into its corresponding state word, XOR `key_len` into `S[N-1]`, and `context_len` into `S[N-2]`; apply INIT.

For each complete 32-byte context block, XOR its eight little-endian words into `S[0..7]` and apply DATA. Always absorb one final block containing the remaining 0–31 bytes, one `0x80` byte, and zero fill; XOR its words into `S[0..7]`, then apply FINAL. This resulting state does not depend on requested output length.

## Counter addressing and extraction

For output block counter `index` (unsigned 64-bit, starting at zero), copy the context-bound state, XOR the low counter word into `Z[N-2]` and high counter word into `Z[N-1]`, then apply OUT. The block is the little-endian serialization of `Z[0..7]`. Each block starts from the same context-bound state; only the required prefix of the last block is returned. Counter wraparound is forbidden. Optimized execution may omit computations that provably cannot affect requested output words, but output must remain byte-identical to this full definition.

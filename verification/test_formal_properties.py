"""Independent exact Bitwuzla verification for the frozen Mutavex final construction cell."""
import argparse
import ctypes
import json
import multiprocessing
import random
import os
import subprocess
import sys
import time
from pathlib import Path

try:
    import bitwuzla
except ImportError:
    bitwuzla = None
import reference as ref

SEED = 0xE1602026
MASK = 0xFFFFFFFF
DOMAINS = tuple(ref.DOMAINS.values())


class BV:
    def __init__(self):
        self.tm = bitwuzla.TermManager()
        self.s = self.tm.mk_bv_sort(32)

    def c(self, value):
        return self.tm.mk_bv_value(self.s, int(value) & MASK)

    def c1(self, value):
        return self.tm.mk_bv_value(self.tm.mk_bv_sort(1), int(value) & 1)

    def app(self, kind, *args, indices=None):
        return self.tm.mk_term(kind, list(args), indices=indices or [])

    def rol(self, x, r):
        return self.app(bitwuzla.Kind.BV_ROL, x, r)

    def ror(self, x, r):
        return self.app(bitwuzla.Kind.BV_ROR, x, r)

    def bit(self, x, index):
        return self.app(bitwuzla.Kind.BV_EXTRACT, x, indices=[index, index])

    def cell_parts(self, a, b, c):
        k = bitwuzla.Kind
        u = self.app(k.BV_MUL, self.app(k.BV_XOR, b, c), self.c(ref.MUL))
        v = self.app(k.BV_XOR, u, self.app(k.BV_SHR, u, self.c(16)))
        r = self.app(k.BV_AND, v, self.c(31))
        q = self.app(k.BV_AND, self.app(k.BV_SHR, v, self.c(6)), self.c(31))
        sel = self.bit(v, 5)
        m = self.app(k.BV_SIGN_EXTEND, sel, indices=[31])
        correction = self.app(k.BV_XOR,
                              self.rol(self.app(k.BV_ADD, v, c), q), b)
        addend = self.app(k.BV_AND, correction,
                          self.app(k.BV_NOT, m))
        z = self.app(k.BV_XOR,
                     self.app(k.BV_ADD, a, addend),
                     self.app(k.BV_AND, correction, m))
        return v, r, q, sel, correction, z, self.rol(z, r)

    def cell(self, a, b, c):
        return self.cell_parts(a, b, c)[-1]

    def inv(self, y, b, c):
        k = bitwuzla.Kind
        _, r, _, _, correction, _, _ = self.cell_parts(self.c(0), b, c)
        v, _, _, _, _, _, _ = self.cell_parts(self.c(0), b, c)
        m = self.app(k.BV_SIGN_EXTEND, self.bit(v, 5), indices=[31])
        z = self.app(k.BV_XOR, self.ror(y, r),
                     self.app(k.BV_AND, correction, m))
        return self.app(k.BV_SUB, z,
                        self.app(k.BV_AND, correction,
                                 self.app(k.BV_NOT, m)))

    def pair(self, a, b, c, d):
        x = self.cell(a, b, c)
        y = self.cell(b, x, d)
        return x, y

    def concrete(self, term, bindings):
        solver = bitwuzla.Bitwuzla(self.tm, bitwuzla.Options())
        subst = {var: self.c(value) for var, value in bindings.items()}
        return int(solver.simplify_term(self.tm.substitute_term(term, subst)).value(10))


def native_adapter(path):
    lib = ctypes.CDLL(str(path))
    u32p = ctypes.POINTER(ctypes.c_uint32)
    u8p = ctypes.POINTER(ctypes.c_uint8)
    lib.mutavex_test_cell.argtypes = [ctypes.c_uint32] * 3
    lib.mutavex_test_cell.restype = ctypes.c_uint32
    lib.mutavex_test_derive_inverse.argtypes = [ctypes.c_uint32] * 3
    lib.mutavex_test_derive_inverse.restype = ctypes.c_uint32
    lib.mutavex_test_derive.argtypes = [u8p, ctypes.c_size_t, u8p,
                                        ctypes.c_size_t, u8p, ctypes.c_size_t]
    lib.mutavex_test_derive.restype = ctypes.c_bool
    lib.mutavex_test_output_block.argtypes = [u32p, ctypes.c_size_t,
                                               ctypes.c_uint64, u8p]
    return lib


def byte_array(value):
    return (ctypes.c_uint8 * len(value)).from_buffer_copy(value) if value else None


def native_derive(lib, key, context, length):
    out = (ctypes.c_uint8 * max(1, length))()
    if not lib.mutavex_test_derive(byte_array(key), len(key),
                                   byte_array(context), len(context), out, length):
        raise AssertionError("native adapter rejected valid derivation")
    return bytes(out[:length])


def native_block(lib, state, index):
    words = (ctypes.c_uint32 * len(state))(*state)
    out = (ctypes.c_uint8 * 32)()
    lib.mutavex_test_output_block(words, len(state), index, out)
    return bytes(out)


def bv_perm(model, state, domain):
    k = bitwuzla.Kind
    s = list(state)
    n = len(s)
    depth = n.bit_length() - 1
    for stage in range(2 * depth):
        dim = ref.dimension(stage, depth, domain)
        mask = 1 << dim
        for i in range(n):
            if i & mask:
                continue
            j = i | mask
            c = model.c(domain + ref.GAMMA * (1 + n * stage + i))
            d = model.c(domain + ref.GAMMA * (1 + n * stage + j))
            s[i] = model.cell(s[i], s[j], c)
            s[j] = model.cell(s[j], s[i], d)
    return s


def bv_initialize(model, key, context_len):
    n = max(16, 2 * (len(key) // 4))
    s = [model.c(ref.GAMMA * (i + 1)) for i in range(n)]
    for i in range(len(key) // 4):
        w = int.from_bytes(key[4*i:4*i+4], "little")
        s[i] = model.app(bitwuzla.Kind.BV_XOR, s[i], model.c(w))
    s[-1] = model.app(bitwuzla.Kind.BV_XOR, s[-1], model.c(len(key)))
    s[-2] = model.app(bitwuzla.Kind.BV_XOR, s[-2], model.c(context_len))
    return bv_perm(model, s, ref.DOMAINS["INIT"])


def bv_bind(model, state, context):
    s = list(state)
    offset = 0
    while len(context) - offset >= 32:
        block = context[offset:offset+32]
        for i in range(8):
            w = int.from_bytes(block[4*i:4*i+4], "little")
            s[i] = model.app(bitwuzla.Kind.BV_XOR, s[i], model.c(w))
        s = bv_perm(model, s, ref.DOMAINS["DATA"])
        offset += 32
    tail = context[offset:]
    final = tail + b"\x80" + bytes(31-len(tail))
    for i in range(8):
        w = int.from_bytes(final[4*i:4*i+4], "little")
        s[i] = model.app(bitwuzla.Kind.BV_XOR, s[i], model.c(w))
    return bv_perm(model, s, ref.DOMAINS["FINAL"])


def bv_output(model, state, index):
    s = list(state)
    s[-2] = model.app(bitwuzla.Kind.BV_XOR, s[-2], model.c(index))
    s[-1] = model.app(bitwuzla.Kind.BV_XOR, s[-1], model.c(index >> 32))
    return bv_perm(model, s, ref.DOMAINS["OUT"])[:8]


def bv_bytes(model, words):
    out = []
    for word in words:
        for shift in range(0, 32, 8):
            out.append(model.app(bitwuzla.Kind.BV_EXTRACT, word,
                                 indices=[shift+7, shift]))
    return bytes(model.concrete(x, {}) for x in out)


def mk_solver(model, seconds=30):
    options = bitwuzla.Options()
    options.set(bitwuzla.Option.PRODUCE_MODELS, True)
    options.set(bitwuzla.Option.TIME_LIMIT_PER, seconds * 1000)
    solver = bitwuzla.Bitwuzla(model.tm, options)
    started = time.monotonic()
    solver.configure_terminator(lambda: time.monotonic() - started > seconds)
    return solver, started


def solve_query(model, formula, vars_to_read=(), seconds=30):
    solver, started = mk_solver(model, seconds)
    solver.assert_formula(formula)
    result = str(solver.check_sat()).lower()
    elapsed = time.monotonic() - started
    values = {}
    if result.endswith("sat") and not result.endswith("unsat"):
        values = {str(v): int(solver.get_value(v).value(10)) for v in vars_to_read}
    return {"status": result, "seconds": elapsed, "values": values}


def formal_checks(model, native):
    k = bitwuzla.Kind
    a, b, c, d = [model.tm.mk_const(model.s, "formal_" + x) for x in "abcd"]
    v, r, _, sel, corr, z, out = model.cell_parts(a, b, c)
    inv = model.inv(out, b, c)
    def neq(x, y): return model.app(k.NOT, model.app(k.EQUAL, x, y))
    checks = {}
    properties = {
        "cell_inverse": (neq(inv, a), (a, b, c, out)),
        "identity_b_eq_c": (neq(model.cell(a, c, c), a), (a, c)),
        "msb_differential": (neq(model.app(k.BV_XOR,
            model.cell(model.app(k.BV_XOR, a, model.c(0x80000000)), b, c),
            model.cell(a, b, c)), model.rol(model.c(0x80000000), r)), (a,b,c)),
        "conditional_xor_differential": (model.app(k.AND,
            model.app(k.EQUAL, model.bit(v,5), model.c1(1)),
            neq(model.app(k.BV_XOR,
                model.cell(model.app(k.BV_XOR,a,d),b,c), model.cell(a,b,c)),
                model.rol(d,r))), (a,b,c,d)),
        "affine_lsb_before_rotation": (neq(model.bit(z,0),
            model.app(k.BV_XOR, model.bit(a,0), model.bit(corr,0))), (a,b,c)),
    }
    for name, (formula, vars_read) in properties.items():
        result = solve_query(model, formula, vars_read)
        if result["status"].endswith("sat") and not result["status"].endswith("unsat"):
            vv = [result["values"][str(x)] for x in vars_read]
            if name == "cell_inverse":
                aa, bb, cc, yy = vv
                if ref.cell_inverse(yy, bb, cc) == aa:
                    raise AssertionError((name, "SAT counterexample failed native reference", vv))
            elif name == "identity_b_eq_c":
                aa, bb = vv
                if ref.cell(aa, bb, bb) == aa:
                    raise AssertionError((name, "SAT counterexample failed native reference", vv))
            elif name == "msb_differential":
                aa, bb, cc = vv
                u = ((bb ^ cc) * ref.MUL) & MASK
                rot = (u ^ (u >> 16)) & 31
                lhs = ref.cell(aa ^ 0x80000000, bb, cc) ^ ref.cell(aa, bb, cc)
                if lhs == ref.rol(0x80000000, rot):
                    raise AssertionError((name, "SAT counterexample failed native reference", vv))
            elif name == "conditional_xor_differential":
                aa, bb, cc, delta = vv
                if (((((bb ^ cc) * ref.MUL) & MASK) ^ ((((bb ^ cc) * ref.MUL) & MASK) >> 16)) >> 5) & 1:
                    u = ((bb ^ cc) * ref.MUL) & MASK
                    rot = (u ^ (u >> 16)) & 31
                    if (ref.cell(aa ^ delta,bb,cc)^ref.cell(aa,bb,cc)) == ref.rol(delta,rot):
                        raise AssertionError((name, "SAT counterexample failed native reference", vv))
            else:
                aa, bb, cc = vv
                _, _, _, _, corr0, z0, _ = model.cell_parts(model.c(aa), model.c(bb), model.c(cc))
                if model.concrete(model.bit(z0,0), {}) == ((aa ^ model.concrete(model.bit(corr0,0),{})) & 1):
                    raise AssertionError((name, "SAT counterexample failed native reference", vv))
        checks[name] = {k: v for k, v in result.items() if k != "values"}
        if result["values"]:
            checks[name]["model"] = result["values"]

    x, y, cc, dd = [model.tm.mk_const(model.s, "formal_pair_" + x) for x in "xycd"]
    p0, p1 = model.pair(x,y,cc,dd)
    recovered_y = model.inv(p1,p0,dd)
    recovered_x = model.inv(p0,recovered_y,cc)
    pair_formula = model.app(k.OR, neq(recovered_x,x), neq(recovered_y,y))
    checks["pair_inverse"] = solve_query(model, pair_formula, (x,y,cc,dd,p0,p1))
    # The complete pair inverse is the composition of these two unrestricted
    # cell-inverse obligations; the expanded query remains separately visible
    # because the nonlinear solver can time out on its larger expression DAG.
    lo, hi, c0, d0 = [model.tm.mk_const(model.s, "pair_proof_" + name)
                      for name in "abcd"]
    middle = model.tm.mk_const(model.s, "pair_proof_middle")
    checks["pair_inverse_second_cell"] = solve_query(
        model, neq(model.inv(model.cell(hi,middle,d0),middle,d0),hi), (hi,middle,d0))
    checks["pair_inverse_first_cell"] = solve_query(
        model, neq(model.inv(model.cell(lo,hi,c0),hi,c0),lo), (lo,hi,c0))
    checks["pair_inverse_composed"] = {
        "status": "unsat" if checks["pair_inverse_second_cell"]["status"] == "unsat"
        and checks["pair_inverse_first_cell"]["status"] == "unsat" else "unknown",
        "proof": "two unrestricted cell inverse obligations compose in reverse pair order"}
    checks["sat_control"] = solve_query(model, neq(model.cell(a,b,c), a), (a,b,c))
    checks["unsat_control"] = solve_query(model, neq(a,a))
    control = checks["sat_control"]["values"]
    if control:
        av, bv, cv = (control[str(term)] for term in (a,b,c))
        if ref.cell(av,bv,cv) == av or native.mutavex_test_cell(av,bv,cv) == av:
            raise AssertionError(("SAT positive control did not reproduce", av,bv,cv))
    return checks


def config_terms(model, b, c):
    v, r, _, sel, correction, _, _ = model.cell_parts(model.c(0), b, c)
    return sel, correction, r


def controller_queries(model, native):
    k = bitwuzla.Kind
    entries = []
    # Constants are stage constants from a real first pair in each domain.
    for domain in DOMAINS:
        for stage in (0, 1):
            n = 16
            cval = (domain + ref.GAMMA * (1 + n * stage)) & MASK
            b1 = model.tm.mk_const(model.s, f"ctrl_b1_{domain}_{stage}")
            b2 = model.tm.mk_const(model.s, f"ctrl_b2_{domain}_{stage}")
            cfg1 = config_terms(model, b1, model.c(cval))
            cfg2 = config_terms(model, b2, model.c(cval))
            eqs = [model.app(k.EQUAL, l, r) for l, r in zip(cfg1, cfg2)]
            same = model.app(k.AND, *eqs)
            query = model.app(k.AND, model.app(k.NOT, model.app(k.EQUAL,b1,b2)), same)
            result = solve_query(model, query, (b1,b2))
            row = {"domain": domain, "stage": stage, "constant": cval,
                   "status": result["status"], "seconds": result["seconds"]}
            if result["status"].endswith("sat") and not result["status"].endswith("unsat"):
                first, second = result["values"][str(b1)], result["values"][str(b2)]
                samples = [((i * 0x9e3779b9) ^ (i >> 3)) & MASK for i in range(1024)]
                if first == second or any(
                        ref.cell(a, first, cval) != ref.cell(a, second, cval) or
                        native.mutavex_test_cell(a,first,cval) !=
                        native.mutavex_test_cell(a,second,cval) for a in samples):
                    raise AssertionError(("controller equivalence native check failed", row, first, second))
                row.update({"b1": first, "b2": second, "native_cases": len(samples)})
            entries.append(row)

    b = model.tm.mk_const(model.s, "identity_b")
    c = model.tm.mk_const(model.s, "identity_c")
    v, r, _, _, correction, _, _ = model.cell_parts(model.c(0), b, c)
    zero = model.app(k.EQUAL, correction, model.c(0))
    rzero = model.app(k.EQUAL, r, model.c(0))
    distinct = model.app(k.NOT, model.app(k.EQUAL,b,c))
    result = solve_query(model, model.app(k.AND,zero,rzero,distinct), (b,c))
    row = {"status": result["status"], "seconds": result["seconds"]}
    if result["status"].endswith("sat") and not result["status"].endswith("unsat"):
        bv, cv = result["values"][str(b)], result["values"][str(c)]
        if bv == cv or ref.cell(bv, bv, cv) != bv or native.mutavex_test_cell(bv,bv,cv) != bv:
            raise AssertionError(("identity configuration native check failed", bv, cv))
        row.update({"b": bv, "c": cv, "native_cases": 1024})
        for a in range(1024):
            av = (a * 0x9e3779b9) & MASK
            if ref.cell(av,bv,cv) != av or native.mutavex_test_cell(av,bv,cv) != av:
                raise AssertionError(("nontrivial identity check", av,bv,cv))
    return entries, row


class CMSBits:
    """Small exact bit-blaster; every gate is emitted as ordinary CNF."""
    def __init__(self):
        self.clauses = []
        self.nvars = 0

    def var(self):
        self.nvars += 1
        return self.nvars

    @staticmethod
    def neg(a):
        return (not a) if isinstance(a, bool) else -a

    def xor(self, a, b):
        if isinstance(a, bool): return self.neg(b) if a else b
        if isinstance(b, bool): return self.neg(a) if b else a
        if a == b: return False
        if a == -b: return True
        z = self.var()
        self.clauses.extend(([-a,-b,-z], [a,b,-z], [a,-b,z], [-a,b,z]))
        return z

    def and_(self, a, b):
        if a is False or b is False: return False
        if a is True: return b
        if b is True: return a
        if a == b: return a
        if a == -b: return False
        z = self.var()
        self.clauses.extend(([-a,-b,z], [a,-z], [b,-z]))
        return z

    def or_(self, a, b):
        return self.neg(self.and_(self.neg(a), self.neg(b)))

    def mux(self, s, yes, no):
        if isinstance(s, bool): return yes if s else no
        if yes == no: return yes
        if yes is True and no is False: return s
        if yes is False and no is True: return -s
        if no is False: return self.and_(s,yes)
        if no is True: return self.or_(self.neg(s),yes)
        if yes is False: return self.and_(self.neg(s),no)
        if yes is True: return self.or_(s,no)
        z = self.var()
        self.clauses.extend(([-s,-yes,z], [-s,yes,-z], [s,-no,z], [s,no,-z]))
        return z

    def xor_vec(self, a, b): return [self.xor(x,y) for x,y in zip(a,b)]
    def and_vec(self, a, b): return [self.and_(x,y) for x,y in zip(a,b)]

    def add(self, a, b, carry=False):
        out=[]
        for x,y in zip(a,b):
            p=self.xor(x,y)
            out.append(self.xor(p,carry))
            carry=self.or_(self.and_(x,y),self.and_(p,carry))
        return out

    def sub(self, a, b): return self.add(a,[self.neg(x) for x in b],True)

    def mul_const(self, x, constant):
        result=[False]*32
        first=True
        for shift in range(32):
            if (constant >> shift) & 1:
                term=[False]*shift + x[:32-shift]
                result=term if first else self.add(result,term)
                first=False
        return result

    def rol(self, x, count, right=False):
        value=list(x)
        for stage, selector in enumerate(count):
            amount=1 << stage
            if right:
                value=[self.mux(selector,value[(i+amount)&31],value[i]) for i in range(32)]
            else:
                value=[self.mux(selector,value[(i-amount)&31],value[i]) for i in range(32)]
        return value

    def config(self, b, c):
        x=self.xor_vec(b,c)
        u=self.mul_const(x,ref.MUL)
        v=[self.xor(u[i],u[i+16]) if i<16 else u[i] for i in range(32)]
        q=v[6:11]
        r=v[:5]
        plus=self.add(v,c)
        correction=self.xor_vec(self.rol(plus,q),b)
        return v[5],correction,r

    def cell(self, a, cfg):
        selector, correction, rotation=cfg
        added=self.add(a,[self.and_(d,self.neg(selector)) for d in correction])
        z=self.xor_vec(added,[self.and_(d,selector) for d in correction])
        return self.rol(z,rotation)

    def inverse(self, y, cfg):
        selector, correction, rotation=cfg
        z=self.xor_vec(self.rol(y,rotation,right=True),
                       [self.and_(d,selector) for d in correction])
        return self.sub(z,[self.and_(d,self.neg(selector)) for d in correction])

    def neq_clause(self, a, b):
        clause=[]
        for x,y in zip(a,b):
            value=self.xor(x,y)
            if value is True: return
            if value is not False: clause.append(value)
        self.clauses.append(clause)

    def equal(self, a, b):
        for x,y in zip(a,b):
            value=self.xor(x,y)
            if value is True: self.clauses.append([])
            elif value is not False: self.clauses.append([-value])


def _cms_child(clauses, requested, result_queue):
    try:
        from pycryptosat import Solver
        solver=Solver(threads=1)
        solver.add_clauses(clauses)
        sat, model=solver.solve()
        picked={str(v):bool(model[v]) for v in requested} if sat is True else {}
        result_queue.put({"status":"sat" if sat is True else "unsat" if sat is False else "unknown",
                          "model":picked})
    except BaseException as exc:
        result_queue.put({"status":"error","error":repr(exc)})


def cms_query(circuit, requested=(), timeout=30):
    ctx=multiprocessing.get_context("fork" if "fork" in multiprocessing.get_all_start_methods() else "spawn")
    q=ctx.Queue()
    process=ctx.Process(target=_cms_child,args=(circuit.clauses,tuple(requested),q))
    start=time.monotonic(); process.start(); process.join(timeout)
    if process.is_alive():
        process.terminate(); process.join()
        return {"status":"unknown","elapsed_seconds":time.monotonic()-start,"reason":"30-second wall timeout"}
    elapsed=time.monotonic()-start
    try:
        result=q.get(timeout=2)
    except Exception:
        return {"status":"unknown","elapsed_seconds":elapsed,"reason":f"worker exit {process.exitcode}"}
    result["elapsed_seconds"]=elapsed
    if result["status"]=="error": raise RuntimeError(result["error"])
    return result


def cryptominisat_checks(native):
    started=time.monotonic()
    rng=random.Random(SEED ^ 0xC25)
    concrete_cases=0
    for _ in range(128):
        av,bv,cv=(rng.getrandbits(32) for _ in range(3))
        bits=CMSBits()
        to_bits=lambda value:[bool((value>>i)&1) for i in range(32)]
        got_bits=bits.cell(to_bits(av),bits.config(to_bits(bv),to_bits(cv)))
        got=sum((1<<i) for i,value in enumerate(got_bits) if value)
        expected=ref.cell(av,bv,cv)
        actual=native.mutavex_test_cell(av,bv,cv)
        if got!=expected or got!=actual:
            raise AssertionError(("CryptoMiniSat Boolean circuit concrete mismatch",av,bv,cv,expected,got,actual))
        concrete_cases+=1
    circuit=CMSBits()
    a=[circuit.var() for _ in range(32)]
    b=[circuit.var() for _ in range(32)]
    c=[circuit.var() for _ in range(32)]
    cfg=circuit.config(b,c)
    out=circuit.cell(a,cfg)
    recovered=circuit.inverse(out,cfg)
    circuit.neq_clause(recovered,a)
    inverse_result=cms_query(circuit,timeout=30)

    msb=CMSBits()
    av=[msb.var() for _ in range(32)]; bv=[msb.var() for _ in range(32)]
    cv=[msb.var() for _ in range(32)]; cfg=msb.config(bv,cv)
    delta=[False]*31+[True]
    low=msb.cell(av,cfg); high=msb.cell(msb.xor_vec(av,delta),cfg)
    delta_rot=msb.rol(delta,cfg[2])
    msb.neq_clause(msb.xor_vec(low,high),delta_rot)
    msb_result=cms_query(msb,timeout=30)

    ctrl=CMSBits()
    cword=[False]*32
    for bit in range(32): cword[bit]=bool((ref.DOMAINS["OUT"]+ref.GAMMA*(1+16*0+0) >> bit)&1)
    b1=[ctrl.var() for _ in range(32)]; b2=[ctrl.var() for _ in range(32)]
    cfg1=ctrl.config(b1,cword); cfg2=ctrl.config(b2,cword)
    ctrl.neq_clause(b1,b2)
    ctrl.equal([cfg1[0]]+cfg1[1]+cfg1[2],[cfg2[0]]+cfg2[1]+cfg2[2])
    controller=cms_query(ctrl,tuple(b1+b2),timeout=30)
    if controller["status"]=="sat":
        values=controller["model"]
        x=sum(int(values[str(lit)])<<i for i,lit in enumerate(b1))
        y=sum(int(values[str(lit)])<<i for i,lit in enumerate(b2))
        const=(ref.DOMAINS["OUT"]+ref.GAMMA)&MASK
        if x==y or any(native.mutavex_test_cell(i,x,const)!=native.mutavex_test_cell(i,y,const)
                       for i in range(1024)):
            raise AssertionError(("CryptoMiniSat controller SAT model failed native check",x,y,const))

    pos=CMSBits(); p=pos.var(); pos.clauses.append([p]); sat_control=cms_query(pos,(p,),timeout=30)
    neg=CMSBits(); q=neg.var(); neg.clauses.extend(([q],[-q])); unsat_control=cms_query(neg,timeout=30)
    return {"version":"5.18.1", "exact_boolean_circuit":True,
            "concrete_model_cases":concrete_cases,
            "inverse_identity":inverse_result,"msb_differential":msb_result,
            "controller_equivalence":controller,"sat_positive_control":sat_control,
            "unsat_positive_control":unsat_control,
            "wall_seconds":time.monotonic()-started}


def claasp_worker(output_path, adapter_path):
    """Model exact 32-bit cell via CLAASP shifts/MODADD and variable rotates."""
    from claasp.cipher import Cipher
    native=native_adapter(adapter_path)
    all_bits=list(range(32))
    count_bits=list(range(27,32))  # CLAASP indexes the most significant bit as zero.
    cipher=Cipher("mutavex_formal_cell","permutation",["a","b","c"],[32,32,32],32)
    cipher.add_round()
    def const(value): return cipher.add_constant_component(32,value & MASK)
    def xor(ids): return cipher.add_XOR_component(ids,[all_bits]*len(ids),32)
    def and2(x,y): return cipher.add_AND_component([x.id,y.id],[all_bits,all_bits],32)
    def add(x,y): return cipher.add_MODADD_component([x.id,y.id],[all_bits,all_bits],32)
    def shift(x,amount): return cipher.add_SHIFT_component([x.id],[all_bits],32,amount)
    x=xor(["b","c"])
    terms=[]
    for bit in range(32):
        if (ref.MUL >> bit)&1:
            terms.append(shift(x,-bit) if bit else x)
    u=terms[0]
    for term in terms[1:]: u=add(u,term)
    v=xor([u.id,shift(u,16).id])
    r=and2(v,const(31)); q=and2(shift(v,6),const(31))
    # Keep c as the third named input when connecting a word-operation component.
    v_plus_c=cipher.add_MODADD_component([v.id,"c"],[all_bits,all_bits],32)
    rotated=cipher.add_variable_rotate_component([v_plus_c.id,q.id],
        [all_bits,count_bits],32,-1)
    correction=xor([rotated.id,"b"])
    selector=and2(shift(v,5),const(1))
    mask=cipher.add_MODSUB_component([const(0).id,selector.id],[all_bits,all_bits],32)
    addend=and2(correction,cipher.add_NOT_component([mask.id],[all_bits],32))
    added=cipher.add_MODADD_component(["a",addend.id],[all_bits,all_bits],32)
    xor_correction=and2(correction,mask)
    z=xor([added.id,xor_correction.id])
    result=cipher.add_variable_rotate_component([z.id,r.id],[all_bits,count_bits],32,-1)
    cipher.add_cipher_output_component([result.id],[all_bits],32)

    rng=random.Random(SEED ^ 0xC1A5)
    cell_cases=pair_cases=0
    for _ in range(64):
        a,b,c=(rng.getrandbits(32) for _ in range(3))
        got=cipher.evaluate([a,b,c])
        expected=ref.cell(a,b,c)
        native_value=native.mutavex_test_cell(a,b,c)
        if int(got)!=expected or int(got)!=native_value:
            raise AssertionError(("CLAASP cell concrete mismatch",a,b,c,expected,got,native_value))
        cell_cases+=1
    # The same exact cell graph represents both ordered pair updates.
    for _ in range(64):
        a,b,c,d=(rng.getrandbits(32) for _ in range(4))
        a1=int(cipher.evaluate([a,b,c]))
        b1=int(cipher.evaluate([b,a1,d]))
        expected_a=ref.cell(a,b,c)
        expected_b=ref.cell(b,expected_a,d)
        native_a=native.mutavex_test_cell(a,b,c)
        native_b=native.mutavex_test_cell(b,native_a,d)
        if (a1,b1)!=(expected_a,expected_b) or (a1,b1)!=(native_a,native_b):
            raise AssertionError(("CLAASP pair concrete mismatch",a,b,c,d,expected_a,expected_b,a1,b1,native_a,native_b))
        pair_cases+=1
    Path(output_path).write_text(json.dumps({"status":"exact concrete model passed",
        "sage":"10.10","claasp":"3.0.0","cell_cases":cell_cases,
        "pair_cases":pair_cases,"constant_multiplication":"modular shift-and-add",
        "variable_rotations":"CLAASP variable rotate components"},indent=2)+"\n",encoding="utf-8")


def run_claasp(args):
    sage_python=Path(args.evidence_dir).parent/"formal-python"/"sage-env"/"bin"/"python"
    if not sage_python.exists():
        return {"status":"BLOCKED","reason":"isolated Sage/CLAASP runtime is not installed"}
    output=Path(args.evidence_dir)/"formal-claasp.json"
    env=os.environ.copy()
    sage_bin=str(sage_python.parent)
    env["PATH"]=sage_bin+os.pathsep+env.get("PATH","")
    deps=str(Path(args.evidence_dir).parent/"formal-python"/"deps")
    deps_py313=str(Path(args.evidence_dir).parent/"formal-python"/"deps-py313")
    env["PYTHONPATH"]=deps_py313+os.pathsep+deps+os.pathsep+str(Path(__file__).parent)+os.pathsep+env.get("PYTHONPATH","")
    completed=subprocess.run([str(sage_python),str(Path(__file__).resolve()),
                              "--claasp-worker",str(output),args.adapter],env=env,
                             stdout=subprocess.PIPE,stderr=subprocess.PIPE,
                             text=True,timeout=300,check=False)
    if completed.returncode:
        return {"status":"UNSUPPORTED_OR_FAILED","returncode":completed.returncode,
                "stderr":completed.stderr[-4000:]}
    return json.loads(output.read_text(encoding="utf-8"))


def main():
    if bitwuzla is None:
        raise RuntimeError("Bitwuzla is required for the primary verification checks")
    parser = argparse.ArgumentParser()
    parser.add_argument("--adapter", required=True)
    parser.add_argument("--evidence-dir", required=True)
    args = parser.parse_args()
    adapter = native_adapter(args.adapter)
    model = BV()
    rng = random.Random(SEED)
    a, b, c = [model.tm.mk_const(model.s, "concrete_" + x) for x in "abc"]
    cell_expr = model.cell(a,b,c)
    inverse_expr = model.inv(cell_expr,b,c)
    cell_cases = inverse_cases = pair_cases = 0
    for _ in range(1024):
        av,bv,cv,dv = [rng.getrandbits(32) for _ in range(4)]
        bindings = {a:av,b:bv,c:cv}
        got = model.concrete(cell_expr,bindings)
        expected = ref.cell(av,bv,cv)
        if got != expected or got != adapter.mutavex_test_cell(av,bv,cv):
            raise AssertionError(("cell",av,bv,cv,expected,got))
        if model.concrete(inverse_expr,bindings) != av or ref.cell_inverse(got,bv,cv) != av:
            raise AssertionError(("inverse",av,bv,cv,got))
        cell_cases += 1
        inverse_cases += 1
        x,y = model.pair(model.c(av),model.c(bv),model.c(cv),model.c(dv))
        px = model.concrete(x,{})
        py = model.concrete(y,{})
        rx,ry = ref.cell(av,bv,cv), ref.cell(bv,ref.cell(av,bv,cv),dv)
        native_x = adapter.mutavex_test_cell(av,bv,cv)
        native_y = adapter.mutavex_test_cell(bv,native_x,dv)
        if (px,py)!=(rx,ry) or (px,py)!=(native_x,native_y):
            raise AssertionError(("pair",av,bv,cv,dv,rx,ry,px,py,native_x,native_y))
        pair_cases += 1
    # Explicit cell boundary fixtures, including both selector values and rotation edges.
    bounds = (0,1,2,0xffff,0x10000,0x7fffffff,0x80000000,0x80000001,
              0xaaaaaaaa,0x55555555,0xfffffffe,0xffffffff)
    boundary_count = 0
    for av in bounds:
        for bv in bounds:
            for cv in bounds:
                got = model.concrete(cell_expr,{a:av,b:bv,c:cv})
                if got != ref.cell(av,bv,cv) or got != adapter.mutavex_test_cell(av,bv,cv):
                    raise AssertionError(("boundary",av,bv,cv,got))
                boundary_count += 1

    derivations = 0
    contexts = (b"", bytes(range(8)), bytes((i*17)&255 for i in range(24)),
                bytes((i*29)&255 for i in range(32)))
    for idx in range(32):
        key = bytes(rng.getrandbits(8) for _ in range(16))
        context = contexts[idx % len(contexts)]
        init = bv_initialize(model,key,len(context))
        state = bv_bind(model,init,context)
        words = bv_output(model,state,0)
        got = bv_bytes(model,words)
        expected = ref.derive(key,context,32)
        native = native_derive(adapter,key,context,32)
        if got != expected or native != expected:
            raise AssertionError(("derivation",idx,key.hex(),context.hex(),expected.hex(),got.hex(),native.hex()))
        derivations += 1

    fixture_path = Path(__file__).parent.parent / "tests" / "vectors.json"
    fixtures = json.loads(fixture_path.read_text(encoding="utf-8"))["fixtures"]
    fixture_count = 0
    for vector in fixtures:
        key = bytes.fromhex(vector["key_hex"])
        context = bytes.fromhex(vector["context_hex"])
        expected = bytes.fromhex(vector["output_136_hex"])
        init = bv_initialize(model, key, len(context))
        state = bv_bind(model, init, context)
        words = bv_output(model, state, 0)
        got = bv_bytes(model, words) + b"".join(
            bv_bytes(model, bv_output(model, state, block)) for block in range(1, 5))
        got = got[:len(expected)]
        if got != expected or ref.derive(key, context, len(expected)) != expected or \
                native_derive(adapter, key, context, len(expected)) != expected:
            raise AssertionError(("frozen fixture", len(key), context.hex(), expected.hex(), got.hex()))
        concrete_state = ref.bind_context(ref.initialize(key, len(context)), context)
        symbolic_state = bv_bind(model, bv_initialize(model, key, len(context)), context)
        for block_fixture in vector["blocks"]:
            index = int(block_fixture["index"], 16)
            expected_block = bytes.fromhex(block_fixture["output_hex"])
            model_block = bv_bytes(model, bv_output(model, symbolic_state, index))
            native = native_block(adapter, concrete_state, index)
            reference = ref.output_block(concrete_state, index)
            if model_block != expected_block or native != expected_block or reference != expected_block:
                raise AssertionError(("frozen output block", len(key), context.hex(), index,
                                      expected_block.hex(), model_block.hex(), native.hex()))
        fixture_count += 1

    formal = formal_checks(model,adapter)
    controllers, identity = controller_queries(model,adapter)
    cryptominisat = cryptominisat_checks(adapter)
    claasp = run_claasp(args)
    results = {"seed":SEED,"bitwuzla":bitwuzla.version(),"cell_cases":cell_cases,
               "inverse_cases":inverse_cases,"pair_cases":pair_cases,
               "boundary_cases":boundary_count,"derivation_cases":derivations,
               "frozen_final_fixtures":fixture_count,
               "frozen_output_blocks":sum(len(v["blocks"]) for v in fixtures),
               "formal":formal,"cryptominisat":cryptominisat,"claasp":claasp,
               "controller_queries":controllers,
               "nontrivial_identity":identity}
    output = Path(args.evidence_dir)
    output.mkdir(parents=True,exist_ok=True)
    (output/"formal-bitwuzla.json").write_text(json.dumps(results,indent=2,sort_keys=True)+"\n",encoding="utf-8")
    print(json.dumps(results,sort_keys=True))


if __name__ == "__main__":
    if len(sys.argv) >= 3 and sys.argv[1] == "--claasp-worker":
        if len(sys.argv) != 4:
            raise SystemExit("CLAASP worker needs output path and native adapter")
        claasp_worker(sys.argv[2],sys.argv[3])
    else:
        main()

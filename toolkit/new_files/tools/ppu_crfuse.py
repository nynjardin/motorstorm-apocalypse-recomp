"""CR compare/branch fusion for lifted PPU functions (local toolkit patch #81).

The lifter emits every compare as a full CR-field write

    { int64_t a = (int32_t)ctx->gpr[3]; int64_t b = (int64_t)0; uint32_t cr_val = ((a < b) ? 8 : (a > b) ? 4 : 2) | ((ctx->xer >> 31) & 1u); ctx->cr = (ctx->cr & ~(0xFu << 28)) | (cr_val << 28); }

and every conditional branch as a one-bit test of that field

    if (((ctx->cr >> 29) & 1)) goto loc_X;

~15 host instructions for the pair (xer load, read-modify-write of ctx->cr in memory, bit
test) instead of 2-3 for a direct `if (a > b) goto loc_X;`. The compiler cannot remove the
write: ctx->cr is memory and the next function may read it.

This pass does two things per function (one emitted line per node):

  A. FORWARD SUBSTITUTION. Walking the lines in order it remembers, for each CR bit, the C
     expression that computes it (compare: `(a < b)`, `(a > b)`, `(a == b)`, FP unordered;
     cror / crand / ...: the same formula over the expressions of its two source bits) and
     the registers that expression reads. A one-bit-test branch on a known bit becomes
     `if ((a < b)) goto loc_X;`. Knowledge is dropped at labels (join points), calls,
     unknown CR lines, and when a statement may write a register the expression reads.

  B. DEAD-WRITE ELIMINATION by backward LIVENESS of the 32 CR bits over the function's own
     control-flow graph. A compare / cror line whose written bits are dead afterwards is
     deleted; deleting a line removes its reads, so chains collapse (iterated to a fixpoint).

Def / use of CR bits per line (bit n of ctx->cr, LSB numbering; CR0 = bits 31..28):
  * compare block, stwcx./stdcx. (CR0), vcmp. (CR6), Rc=1 forms  -> full def of their field
  * cror/crand/... family                                        -> use of the 2 source
                                                                    bits, def of the target bit
  * `((ctx->cr >> N) & 1)` anywhere on a line                    -> use of bit N
  * any other mention of ctx->cr (mfcr, mtcrf, mcrf, ...)        -> use of ALL bits, no def
  * a call (`ctx->lr = H; func_X(ctx); DRAIN_TRAMPOLINE(ctx);`, ps3_indirect_call,
    lv2_syscall)                                                 -> def of the volatile fields
                                                                    CR0, CR1, CR5-CR7 (PPC64 ELF
                                                                    ABI: the callee may clobber
                                                                    them, nothing is passed in
                                                                    them)
  * `return;` (blr)                                              -> CR2-CR4 live (non-volatile:
                                                                    part of the return contract)
  * a hand-off (`g_trampoline_fn = ...; return;`, switch dispatch, falling off the end,
    unknown goto target)                                         -> ALL bits live
`strict=True` drops the ABI assumptions: every call and every return keeps all bits live. A
function whose own code reads a volatile CR bit after a call without setting it again (it
relies on the callee) is redone strictly (3 of 50 959 functions in MotorStorm 1.06).

Usage from the lifter: `fuse_function(body_lines)`; from a script on emitted text, see
MotorStorm/scripts/cr_fuse_tree.py.
"""
from __future__ import annotations

import re
from collections import Counter

ALL = 0xFFFFFFFF


def _fmask(field: int) -> int:
    """Bit mask of CR field `field` (CR0 = 0xF0000000)."""
    return 0xF << (28 - 4 * field)


# PPC64 ELF ABI: CR2, CR3, CR4 are non-volatile.
NONVOL = _fmask(2) | _fmask(3) | _fmask(4)
VOLATILE = ALL & ~NONVOL

_LABEL_RE = re.compile(r"^[A-Za-z_]\w*:$")
_GOTO_RE = re.compile(r"\bgoto (\w+)")
_RETURN_RE = re.compile(r"\breturn\b")
_CTX_ARG_RE = re.compile(r"\bctx\b(?!->)")

# The two compare blocks the lifter emits (integer: has the SO term; FP: unordered -> 1).
_CMP_INT_RE = re.compile(
    r"^\{ (?P<t>u?int64_t) a = (?P<a>[^;]*); (?P=t) b = (?P<b>[^;]*); "
    r"uint32_t cr_val = \(\(a < b\) \? 8 : \(a > b\) \? 4 : 2\) \| \(\(ctx->xer >> 31\) & 1u\); "
    r"ctx->cr = \(ctx->cr & ~\(0xFu << (?P<s>\d+)\)\) \| \(cr_val << (?P=s)\); \}$")
_CMP_FP_RE = re.compile(
    r"^\{ (?P<t>double) a = (?P<a>[^;]*); (?P=t) b = (?P<b>[^;]*); "
    r"uint32_t cr_val = \(a != a \|\| b != b\) \? 1 : \(a < b\) \? 8 : \(a > b\) \? 4 : 2; "
    r"ctx->cr = \(ctx->cr & ~\(0xFu << (?P<s>\d+)\)\) \| \(cr_val << (?P=s)\); \}$")
# One-bit CR tests: `if (((ctx->cr >> 29) & 1)) REST` / `if ((!((ctx->cr >> 29) & 1))) REST`.
_COND_POS_RE = re.compile(r"^if \(\(\(ctx->cr >> (\d+)\) & 1\)\) (.*)$")
_COND_NEG_RE = re.compile(r"^if \(\(!\(\(ctx->cr >> (\d+)\) & 1\)\)\) (.*)$")
# cror / crand / crnor / ... : two bits in, one bit out.
_LOGIC_FULL_RE = re.compile(
    r"^\{ uint32_t a = \(ctx->cr >> \(31 - (\d+)\)\) & 1; uint32_t b = \(ctx->cr >> \(31 - (\d+)\)\) & 1; "
    r"ctx->cr = \(ctx->cr & ~\(1u << \(31 - (\d+)\)\)\) \| \(\((?P<f>[ab~&|^() 1]+)\) << \(31 - \3\)\); \}$")
# Pieces of CR lines we can model exactly (each is counted against the `ctx->cr` mentions).
_BITREAD_RE = re.compile(r"\(ctx->cr >> (\d+)\) & 1\)")                       # 1 mention
_LOGIC_READ_RE = re.compile(r"\(ctx->cr >> \(31 - (\d+)\)\) & 1;")           # 1 mention
_LOGIC_WRITE_RE = re.compile(
    r"ctx->cr = \(ctx->cr & ~\(1u << \(31 - (\d+)\)\)\) \| \(\(.*?\) << \(31 - \1\)\);")  # 2
_FIELD_WRITE_RE = re.compile(r"ctx->cr = \(ctx->cr & ~\(0xFu << (\d+)\)\) \| \(")      # 2
_MASK_WRITE_RE = re.compile(r"ctx->cr = \(ctx->cr & ~(0x[0-9A-Fa-f]+)u\) \| \(_c6 << \d+\);")  # 2 (vcmp.)
_RC_WRITE_RE = re.compile(r"ctx->cr = \(ctx->cr & (0x[0-9A-Fa-f]+)u\) \| \(_c << \d+\);")  # 2 (Rc=1)
# Calls that return to the next line.
_CALL_RE = re.compile(
    r"^ctx->lr = 0x[0-9A-Fa-f]+; (?:func_[0-9A-Fa-f]+|ps3_indirect_call)\(ctx\); DRAIN_TRAMPOLINE\(ctx\);$")
# Operand expressions we accept to re-evaluate later (registers / immediates only).
_SIMPLE_OPERAND_RE = re.compile(
    r"^(?:\((?:u?int(?:8|16|32|64)_t)\))*(?:ctx->gpr\[\d+\]|ctx->fpr\[\d+\]|-?\d+|0x[0-9A-Fa-f]+)u?$")
_REG_RE = re.compile(r"ctx->(gpr|fpr)\[(\d+)\]")
# Register writes (conservative): assignment, address taken, or a non-literal index.
_REG_ASSIGN_RE = re.compile(r"ctx->(gpr|fpr)\[(\d+)\]\s*(?:<<|>>|[-+*/%&|^])?=(?!=)")
_REG_ADDR_RE = re.compile(r"&ctx->(gpr|fpr)\[(\d+)\]")
_REG_VAR_RE = re.compile(r"ctx->(?:gpr|fpr)\[(?!\d+\])")
# Rest-of-line forms a substituted consumer may keep: goto, plain return, tail hand-off.
_REST_OK_RE = re.compile(
    r"^(?:goto \w+;|return;|\{ g_trampoline_fn = \(void\(\*\)\(void\*\)\)func_[0-9A-Fa-f]+; return; \})"
    r"(?: /\*[^*]*\*/)?$")
# Lines after which control never reaches the next line.
_UNCOND_RE = re.compile(
    r"^(?:return;|goto \w+;|switch \(.*|ps3_hle_call\(.*\); return;"
    r"|\{ g_trampoline_fn = \(void\(\*\)\(void\*\)\)func_[0-9A-Fa-f]+; return; \})(?:\s*/\*.*\*/)?$")

# (function lines, index of the offending call, volatile bits read after it, first read line):
# for diagnosis of the ABI fallback
FALLBACK_LOG: list = []


def _cr_line_model(s: str):
    """(use mask, def mask, precise) for a line that mentions ctx->cr."""
    nm = s.count("ctx->cr")
    use = 0
    dfn = 0
    seen = 0
    for m in _BITREAD_RE.finditer(s):
        use |= 1 << int(m.group(1))
        seen += 1
    for m in _LOGIC_READ_RE.finditer(s):
        use |= 1 << (31 - int(m.group(1)))
        seen += 1
    for m in _LOGIC_WRITE_RE.finditer(s):
        dfn |= 1 << (31 - int(m.group(1)))
        seen += 2
    for m in _FIELD_WRITE_RE.finditer(s):
        sh = int(m.group(1))
        if sh % 4 or sh > 28:
            return ALL, 0, False
        dfn |= 0xF << sh
        seen += 2
    for m in _MASK_WRITE_RE.finditer(s):  # `cr & ~M` clears M, then M's bits are rewritten
        dfn |= int(m.group(1), 16) & ALL
        seen += 2
    for m in _RC_WRITE_RE.finditer(s):
        dfn |= ~int(m.group(1), 16) & ALL
        seen += 2
    if seen != nm:
        return ALL, 0, False
    return use, dfn, True


def _cmp_cond(kind: str, ta: str, a: str, b: str, bit: int):
    """C condition (no negation) for CR bit `bit` (3 LT, 2 GT, 1 EQ, 0 SO) of a compare."""
    if kind == "fp":
        if bit == 3:
            return f"(({a}) < ({b}))"
        if bit == 2:
            return f"(({a}) > ({b}))"
        if bit == 1:
            return f"(({a}) == ({b}))"
        return f"((({a}) != ({a})) || (({b}) != ({b})))"
    if bit == 0:  # SO comes from XER, not from the operands
        return None
    op = {3: "<", 2: ">", 1: "=="}[bit]
    return f"(({ta})({a}) {op} ({ta})({b}))"


def _find_compares(S: list[str]) -> dict[int, tuple]:
    """Index -> (kind, type, a, b, shift) of the compare blocks among the stripped lines."""
    cmp_info: dict[int, tuple] = {}
    for i, s in enumerate(S):
        if s.startswith("{ ") and "cr_val" in s:
            m = _CMP_INT_RE.match(s)
            kind = "int"
            if not m:
                m = _CMP_FP_RE.match(s)
                kind = "fp"
            if m:
                shift = int(m.group("s"))
                if shift % 4 == 0 and 0 <= shift <= 28:
                    cmp_info[i] = (kind, m.group("t"), m.group("a"), m.group("b"), shift)
    return cmp_info


def _line_facts(lines, S, strict, cmp_info):
    """Per-line (use, puse, dfn, exit, falls, goto targets) of the CR liveness problem."""
    n = len(lines)
    labels: dict[str, int] = {}
    for i, s in enumerate(S):
        if s.endswith(":") and _LABEL_RE.match(s):
            labels[s[:-1]] = i
    use = [0] * n
    puse = [0] * n           # same as `use` but unknown lines read nothing (ABI sanity check)
    dfn = [0] * n
    exitm = [0] * n          # live mask contributed by leaving the function at this line
    falls = [True] * n       # control may continue to line i+1
    tgts: list[tuple] = [()] * n  # goto targets (line indexes); -1 = unknown (-> ALL)
    for i, s in enumerate(S):
        if not s:
            continue
        if s.endswith(":") and _LABEL_RE.match(s):
            continue
        if i in cmp_info:
            dfn[i] = 0xF << cmp_info[i][4]
            continue
        if "ctx->cr" in s:
            u, d, precise = _cr_line_model(s)
            use[i] = u
            dfn[i] = d
            if precise:
                puse[i] = u
        gt = _GOTO_RE.findall(s)
        is_ret = _RETURN_RE.search(s) is not None
        if gt:
            tgts[i] = tuple(labels.get(g, -1) for g in gt)
        if is_ret:
            if strict or "g_trampoline_fn" in s or "ps3_indirect_call" in s or s.startswith("switch"):
                exitm[i] = ALL
            else:
                exitm[i] = NONVOL
        if (gt or is_ret) and _UNCOND_RE.match(s):
            # exact unconditional forms only: anything else keeps the fall-through edge
            # (a superset of edges can only add liveness, never lose it)
            falls[i] = False
        if _CALL_RE.match(s) or s.startswith("lv2_syscall("):
            if strict:
                use[i] = ALL
            else:
                dfn[i] = VOLATILE
        elif "DRAIN_TRAMPOLINE" in s:
            # conditional call (`ctx->lr = H; if (N) { ... }`): may or may not happen
            if strict:
                use[i] = ALL

    return use, puse, dfn, exitm, falls, tgts


def _solve(n, use_arr, dfn, exit_arr, falls, tgts, end_mask):
    """Backward liveness fixpoint: live-in mask of every line (index n = falling off the end)."""
    li_ = [0] * (n + 1)
    li_[n] = end_mask
    changed = True
    while changed:
        changed = False
        for i in range(n - 1, -1, -1):
            out = exit_arr[i]
            if falls[i]:
                out |= li_[i + 1]
            for t in tgts[i]:
                out |= end_mask if t < 0 else li_[t]
            v = use_arr[i] | (out & ~dfn[i])
            if v != li_[i]:
                li_[i] = v
                changed = True
    return li_


def entry_live(lines: list[str]) -> int:
    """CR bits a function reads before writing them, in the (ABI) model of this pass: used to
    check a transformation (it may only shrink)."""
    S = [l.strip() for l in lines]
    cmp_info = _find_compares(S)
    use, _puse, dfn, exitm, falls, tgts = _line_facts(lines, S, False, cmp_info)
    return _solve(len(lines), use, dfn, exitm, falls, tgts, ALL)[0]



def fuse_function(lines: list[str], strict: bool = False, stats: Counter | None = None) -> list[str]:
    """Return `lines` (one emitted C statement or label per element) with CR compares
    substituted into their consumers and the dead CR writes deleted. Pure function;
    indentation of kept lines unchanged. The input list itself is returned when nothing
    changed."""
    n = len(lines)
    S = [l.strip() for l in lines]
    outer = stats if stats is not None else Counter()
    st: Counter = Counter()  # merged into `outer` on return (an ABI fallback discards it)

    # ---- fast exit: no compare block -> nothing to do -------------------------------
    cmp_info = _find_compares(S)
    if not cmp_info:
        return lines
    st["compares"] += len(cmp_info)
    st["functions with compares"] += 1

    use, puse, dfn, exitm, falls, tgts = _line_facts(lines, S, strict, cmp_info)

    # ---- A. forward substitution ----------------------------------------------------------
    # known[bit] = (C expression of the bit's value, registers it reads)
    known: dict[int, tuple] = {}
    subs: dict[int, str] = {}
    for k, s in enumerate(S):
        if not s:
            continue
        if s.endswith(":") and _LABEL_RE.match(s):
            known.clear()
            continue
        if k in cmp_info:
            kind, ta, a, b, shift = cmp_info[k]
            for bb in range(shift, shift + 4):
                known.pop(bb, None)
            if _SIMPLE_OPERAND_RE.match(a) and _SIMPLE_OPERAND_RE.match(b):
                regs = frozenset((m.group(1), m.group(2)) for m in _REG_RE.finditer(a + " " + b))
                for bit in range(4):
                    c = _cmp_cond(kind, ta, a, b, bit)
                    if c is not None:
                        known[shift + bit] = (c, regs)
            continue
        if "ctx->cr" in s:
            m = _COND_POS_RE.match(s)
            neg = False
            if not m:
                m = _COND_NEG_RE.match(s)
                neg = m is not None
            if m:
                e = known.get(int(m.group(1)))
                if e is not None and _REST_OK_RE.match(m.group(2)):
                    ind = lines[k][: len(lines[k]) - len(lines[k].lstrip())]
                    c = f"(!{e[0]})" if neg else e[0]
                    subs[k] = f"{ind}if ({c}) {m.group(2)} /*cf*/"
                    use[k] = puse[k] = 0
                    st["branches substituted"] += 1
                continue  # a pure read: the state is unchanged
            ml = _LOGIC_FULL_RE.match(s)
            if ml:
                bit_a, bit_b, bit_d = 31 - int(ml.group(1)), 31 - int(ml.group(2)), 31 - int(ml.group(3))
                ea, eb = known.get(bit_a), known.get(bit_b)
                known.pop(bit_d, None)
                if ea is not None and eb is not None:
                    f = ml.group("f")
                    f = re.sub(r"\ba\b", lambda _m: "(" + ea[0] + ")", f)
                    f = re.sub(r"\bb\b", lambda _m: "(" + eb[0] + ")", f)
                    known[bit_d] = ("(" + f + ")", ea[1] | eb[1])
                continue
            # any other CR line: exactly modelled writes drop their bits, an unknown form may
            # have written anything. It may also write a register (mfcr, Rc=1): fall through.
            _u, d_, precise_ = _cr_line_model(s)
            if precise_:
                for bit in range(32):
                    if d_ >> bit & 1:
                        known.pop(bit, None)
            else:
                known.clear()
        if known:
            if _CTX_ARG_RE.search(s):
                known.clear()  # a call: it may write any register
                continue
            if _REG_VAR_RE.search(s):
                known.clear()
                continue
            written = {(m.group(1), m.group(2)) for m in _REG_ASSIGN_RE.finditer(s)}
            written |= {(m.group(1), m.group(2)) for m in _REG_ADDR_RE.finditer(s)}
            if written:
                for bit in [b for b, e in known.items() if e[1] & written]:
                    del known[bit]

    # ---- backward liveness ----------------------------------------------------------------
    def solve(use_arr, exit_arr, end_mask):
        return _solve(n, use_arr, dfn, exit_arr, falls, tgts, end_mask)

    def out_of(i: int, li_, exit_arr, end_mask) -> int:
        out = exit_arr[i]
        if falls[i]:
            out |= li_[i + 1]
        for t in tgts[i]:
            out |= end_mask if t < 0 else li_[t]
        return out

    # ---- ABI sanity: code that reads a volatile CR bit (a real one-bit test) after a call,
    # without setting it again, relies on the callee leaving CR alone. The ABI model is then
    # wrong HERE: redo the function strictly. Only exactly-modelled reads count (a use-all
    # line, or a hand-off, is conservatism, not evidence).
    if not strict:
        zero = [0] * n
        lp = solve(puse, zero, 0)
        for i in range(n):
            if dfn[i] == VOLATILE and (out_of(i, lp, zero, 0) & VOLATILE):
                outer["abi fallback functions"] += 1
                if len(FALLBACK_LOG) < 400:
                    bits = out_of(i, lp, zero, 0) & VOLATILE
                    bit = bits & -bits
                    # first line that reads `bit` reachable from the call without a def
                    seen: set[int] = set()
                    stack = [i]
                    rd = -1
                    first = True
                    while stack:
                        x = stack.pop()
                        if not first:
                            if x >= n or x < 0 or x in seen:
                                continue
                            seen.add(x)
                            if puse[x] & bit:
                                rd = x
                                break
                            if dfn[x] & bit:
                                continue
                        first = False
                        if falls[x]:
                            stack.append(x + 1)
                        stack.extend(tgts[x])
                    FALLBACK_LOG.append((lines, i, bits, rd))
                return fuse_function(lines, True, outer)

    # ---- B. dead-write elimination (fixpoint: a deleted line stops reading its sources) ----
    cand = [i for i in cmp_info]
    cand += [i for i, s in enumerate(S) if i not in cmp_info and s.startswith("{ uint32_t a = (ctx->cr")
             and _LOGIC_FULL_RE.match(s)]
    dead: set[int] = set()
    while True:
        live_in = solve(use, exitm, ALL)  # falling off the end / unknown target = hand-off
        new = [i for i in cand if i not in dead and not (out_of(i, live_in, exitm, ALL) & dfn[i])]
        if not new:
            break
        for i in new:
            dead.add(i)
            use[i] = 0
            dfn[i] = 0
    for i in dead:
        st["compares deleted" if i in cmp_info else "CR logic lines deleted"] += 1
    st["compares kept"] += sum(1 for i in cmp_info if i not in dead)

    outer.update(st)
    if not dead and not subs:
        return lines
    out: list[str] = []
    for i, l in enumerate(lines):
        if i in dead:
            continue
        out.append(subs.get(i, l))
    return out

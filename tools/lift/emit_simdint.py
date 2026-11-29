"""Integer SIMD (MMX on 64-bit c->mm[], SSE2 on 128-bit XMM) the Rayman Origins code never needed: unpacks, packs
with saturation, 16-bit multiplies and multiply-adds, saturating adds, averages, word shifts and shuffles, the
MMX <-> float conversions and the non-temporal stores. Shovel Knight's image code and FMOD Ex's mixer use them.

What it does: every operation is written once over lanes of an XMM union. An MMX operand is loaded into the low
half of a temporary (the high half is zero and ignored) and only the low 8 bytes are stored back, so the same
lane loops serve both widths (`n` = lanes in 8 or 16 bytes).
What it does not do: 3DNow! (pfadd, pfmul...: the runtime's cpuid reports no 3DNow!, so those paths never run) or
the MMX/SSE forms emit_sse.py already handles.
"""
from ops import Unsupported

SAT8 = "USF_SAT(%s, -128, 127)"
SATU8 = "USF_SAT(%s, 0, 255)"
SAT16 = "USF_SAT(%s, -32768, 32767)"
SATU16 = "USF_SAT(%s, 0, 65535)"


def _regs(m, ins, o, is_mm, mm, is_xmm, x, src128):
    """(dest load, source load, dest store template, bytes) for the instruction's width."""
    ops = ins.operands
    d, s = ops[0], ops[1] if len(ops) > 1 else None
    if is_mm(o, d):
        D = mm(o, d)
        if s is None:
            src = None
        elif is_mm(o, s):
            src = "(XMM){.q = {%s, 0}}" % mm(o, s)
        elif s.type == 3:
            src = "(XMM){.q = {R64(%s), 0}}" % o.addr(s)
        elif s.type == 2:
            src = None
        else:
            raise Unsupported("MMX source " + m)
        return "(XMM){.q = {%s, 0}}" % D, src, "%s = t.q[0];" % D, 8
    D = x(o, d)
    src = None if s is None or s.type == 2 else src128(o, s)
    return D, src, "%s = t;" % D, 16


def _lanes(body, n):
    return "for (int i = 0; i < %d; i++) %s" % (n, body)


def emit(m, ins, o, is_mm, mm, is_xmm, x, src128):
    """C lines for the instruction, or None when this module does not know it."""
    ops = ins.operands
    # conversions and stores first: they mix register kinds
    if m == "cvtpi2ps":                                         # xmm.f[0..1] = (float) two int32 of mm/m64
        s = ops[1]
        v = mm(o, s) if is_mm(o, s) else "R64(%s)" % o.addr(s)
        D = x(o, ops[0])
        return ["{ uint64_t v = %s; %s.f[0] = (float)(int32_t)(uint32_t)v; %s.f[1] = (float)(int32_t)(v >> 32); }"
                % (v, D, D)]
    if m in ("cvtps2pi", "cvttps2pi"):                          # mm = two int32 from the low floats of xmm/m64
        s = ops[1]
        fn = "sse_cvtt" if m == "cvttps2pi" else "sse_cvt"
        if is_xmm(o, s):
            a, b = "%s.f[0]" % x(o, s), "%s.f[1]" % x(o, s)
        else:
            a, b = "RF32(%s)" % o.addr(s), "RF32(%s + 4u)" % o.addr(s)
        return ["%s = (uint64_t)%s(%s) | ((uint64_t)%s(%s) << 32);" % (mm(o, ops[0]), fn, a, fn, b)]
    if m in ("movntps", "movntpd", "movntdq"):
        return ["xmm_store(%s, %s);" % (o.addr(ops[0]), x(o, ops[1]))]
    if m == "movntq":
        return ["W64(%s, %s);" % (o.addr(ops[0]), mm(o, ops[1]))]
    if m == "movnti":
        return ["W32(%s, %s);" % (o.addr(ops[0]), o.read(ops[1], 4))]

    try:
        X, Y, store, nb = _regs(m, ins, o, is_mm, mm, is_xmm, x, src128)
    except Unsupported:
        return None
    nw, nd = nb // 2, nb // 4
    imm = ops[-1].imm if ops[-1].type == 2 else None
    body = None
    unpack = {"punpcklbw": ("b", nb), "punpckhbw": ("b", nb), "punpcklwd": ("w", nw), "punpckhwd": ("w", nw),
              "punpckldq": ("u", nd), "punpckhdq": ("u", nd)}
    if m in unpack:
        lane, n = unpack[m]
        off = n // 2 if "h" in m[5:7] else 0
        body = _lanes("{ t.%s[2 * i] = x.%s[i + %d]; t.%s[2 * i + 1] = y.%s[i + %d]; }" % (lane, lane, off, lane, lane, off),
                      n // 2)
    elif m == "packsswb":
        body = _lanes("{ t.b[i] = (uint8_t)%s; t.b[%d + i] = (uint8_t)%s; }" % (
            SAT8 % "(int16_t)x.w[i]", nw, SAT8 % "(int16_t)y.w[i]"), nw)
    elif m == "packuswb":
        body = _lanes("{ t.b[i] = (uint8_t)%s; t.b[%d + i] = (uint8_t)%s; }" % (
            SATU8 % "(int16_t)x.w[i]", nw, SATU8 % "(int16_t)y.w[i]"), nw)
    elif m == "packssdw":
        body = _lanes("{ t.w[i] = (uint16_t)%s; t.w[%d + i] = (uint16_t)%s; }" % (
            SAT16 % "x.i[i]", nd, SAT16 % "y.i[i]"), nd)
    elif m in ("paddb", "psubb", "paddw", "psubw", "paddd", "psubd", "paddq", "psubq"):
        lane, n = {"b": ("b", nb), "w": ("w", nw), "d": ("u", nd), "q": ("q", nb // 8)}[m[-1]]
        body = _lanes("t.%s[i] = x.%s[i] %s y.%s[i];" % (lane, lane, "+" if m.startswith("padd") else "-", lane), n)
    elif m in ("paddsb", "psubsb", "paddusb", "psubusb"):
        op = "+" if m.startswith("padd") else "-"
        ty, sat = ("int8_t", SAT8) if m in ("paddsb", "psubsb") else ("uint8_t", SATU8)
        body = _lanes("t.b[i] = (uint8_t)%s;" % (sat % "((int)(%s)x.b[i] %s (int)(%s)y.b[i])" % (ty, op, ty)), nb)
    elif m in ("paddsw", "psubsw", "paddusw", "psubusw"):
        op = "+" if m.startswith("padd") else "-"
        ty, sat = ("int16_t", SAT16) if m in ("paddsw", "psubsw") else ("uint16_t", SATU16)
        body = _lanes("t.w[i] = (uint16_t)%s;" % (sat % "((int)(%s)x.w[i] %s (int)(%s)y.w[i])" % (ty, op, ty)), nw)
    elif m == "pmullw":
        body = _lanes("t.w[i] = (uint16_t)((int32_t)(int16_t)x.w[i] * (int16_t)y.w[i]);", nw)
    elif m == "pmulhw":
        body = _lanes("t.w[i] = (uint16_t)(((int32_t)(int16_t)x.w[i] * (int16_t)y.w[i]) >> 16);", nw)
    elif m == "pmulhuw":
        body = _lanes("t.w[i] = (uint16_t)(((uint32_t)x.w[i] * y.w[i]) >> 16);", nw)
    elif m == "pmaddwd":
        body = _lanes("t.i[i] = (int32_t)((int32_t)(int16_t)x.w[2 * i] * (int16_t)y.w[2 * i] + "
                      "(int32_t)(int16_t)x.w[2 * i + 1] * (int16_t)y.w[2 * i + 1]);", nd)
    elif m in ("pavgb", "pavgw"):
        lane, n = ("b", nb) if m == "pavgb" else ("w", nw)
        body = _lanes("t.%s[i] = (x.%s[i] + y.%s[i] + 1) >> 1;" % (lane, lane, lane), n)
    elif m in ("pcmpeqb", "pcmpeqw", "pcmpeqd", "pcmpgtb", "pcmpgtw", "pcmpgtd"):
        lane, n, sty = {"b": ("b", nb, "int8_t"), "w": ("w", nw, "int16_t"), "d": ("u", nd, "int32_t")}[m[-1]]
        cmp = "x.%s[i] == y.%s[i]" % (lane, lane) if "eq" in m else "(%s)x.%s[i] > (%s)y.%s[i]" % (sty, lane, sty, lane)
        body = _lanes("t.%s[i] = (%s) ? ~0u : 0u;" % (lane, cmp), n)
    elif m in ("pmaxsw", "pminsw", "pmaxub", "pminub"):
        lane, n, ty = ("w", nw, "int16_t") if m.endswith("sw") else ("b", nb, "uint8_t")
        rel = ">" if "max" in m else "<"
        body = _lanes("t.%s[i] = ((%s)x.%s[i] %s (%s)y.%s[i]) ? x.%s[i] : y.%s[i];" % (lane, ty, lane, rel, ty, lane, lane, lane), n)
    elif m in ("pand", "por", "pxor", "pandn"):
        expr = {"pand": "x.q[i] & y.q[i]", "por": "x.q[i] | y.q[i]", "pxor": "x.q[i] ^ y.q[i]", "pandn": "~x.q[i] & y.q[i]"}[m]
        body = _lanes("t.q[i] = %s;" % expr, nb // 8)
    elif m in ("psllw", "psrlw", "psraw", "pslld", "psrld", "psrad", "psllq", "psrlq"):
        lane, n, bits, sty = {"w": ("w", nw, 16, "int16_t"), "d": ("u", nd, 32, "int32_t"), "q": ("q", nb // 8, 64, "int64_t")}[m[-1]]
        k = str(imm) if imm is not None else "y.q[0]"
        if m[2:4] == "ra":
            body = "{ uint64_t k = %s; if (k > %d) k = %d; %s }" % (k, bits - 1, bits - 1,
                                                                   _lanes("t.%s[i] = (%s)x.%s[i] >> k;" % (lane, sty, lane), n))
        else:
            op = "<<" if m[2:4] == "ll" else ">>"
            body = "{ uint64_t k = %s; %s }" % (k, _lanes("t.%s[i] = k > %d ? 0 : x.%s[i] %s k;" % (lane, bits - 1, lane, op), n))
    elif m in ("pshuflw", "pshufhw", "pshufw"):
        sel = [(imm >> (2 * i)) & 3 for i in range(4)]
        base = 4 if m == "pshufhw" else 0
        Ysrc = Y if Y is not None else X
        return ["{ XMM y = %s, t = y; %s %s }" % (Ysrc, " ".join("t.w[%d] = y.w[%d];" % (base + i, base + sel[i]) for i in range(4)),
                                                store)]
    elif m == "psadbw":
        body = "{ uint32_t s0 = 0, s1 = 0; for (int i = 0; i < 8; i++) { s0 += x.b[i] > y.b[i] ? x.b[i] - y.b[i] : y.b[i] - x.b[i]; " \
               "s1 += x.b[8 + i] > y.b[8 + i] ? x.b[8 + i] - y.b[8 + i] : y.b[8 + i] - x.b[8 + i]; } t = (XMM){0}; t.q[0] = s0; " \
               "if (%d == 16) t.q[1] = s1; }" % nb
    if body is None:
        return None
    if Y is None and imm is None:
        raise Unsupported("SIMD source " + m)
    return ["{ XMM x = %s, y = %s, t = x; (void)y; %s %s }" % (X, Y if Y is not None else "(XMM){0}", body, store)]

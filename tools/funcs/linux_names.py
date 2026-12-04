#!/usr/bin/env python3
"""Names for the Windows executable's functions, taken from the Linux build of the same game (GOG 4.1, not stripped).

The Linux build (private/linux-ref/ShovelKnight32, ELF i386, from the player's own GOG installer) keeps ~22,600
function names; ShovelKnight.exe (GOG 4.1a) keeps none. Both come from the same source, so a function uses the same
string literals and calls the same functions on both sides. Matching, in rounds:
  1. strings: a function whose set of referenced C strings is unique on both sides and the same on both;
  2. near strings: the best Jaccard match of the string sets (>= 0.75, clearly better than the runner-up);
  3. calls: for a matched pair, the direct calls in order; when both lists have the same length, callee i matches
     callee i (repeated until nothing new is found).
Output: private/analysis/names.json {"0x0046ffc0": "Achievements::IsAchievementUnlocked(int)", ...} and counts.
What it does not do: prove a match (a guess can be wrong where a function was changed between 4.1 and 4.1a), or
rename anything in the lifted code.

usage: .venv/bin/python -I tools/funcs/linux_names.py [--elf private/linux-ref/ShovelKnight32]
       .venv/bin/python -I tools/funcs/linux_names.py --lookup 0x470190
"""
import argparse
import difflib
import json
import os
import struct
import subprocess
import sys
from collections import defaultdict

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from capstone import CS_ARCH_X86, CS_MODE_32, Cs  # noqa: E402
from capstone import x86 as X  # noqa: E402
from pe32 import DEFAULT_EXE, DEFAULT_GAME, Image  # noqa: E402

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..")
OUT = os.path.join(ROOT, "private", "analysis", "names.json")


class Elf:
    """Just enough of an ELF32 executable: its allocated sections, to read bytes at a virtual address."""

    def __init__(self, path):
        self.raw = open(path, "rb").read()
        r = self.raw
        shoff, = struct.unpack_from("<I", r, 0x20)
        shentsize, shnum, shstrndx = struct.unpack_from("<HHH", r, 0x2E)
        heads = [struct.unpack_from("<IIIIIIIIII", r, shoff + i * shentsize) for i in range(shnum)]
        strtab = heads[shstrndx]
        self.sections = []
        for h in heads:
            name_off, typ, flags, addr, off, size = h[:6]
            end = r.find(b"\0", strtab[4] + name_off)
            name = r[strtab[4] + name_off:end].decode()
            if addr and typ != 8:                                 # allocated, not .bss
                self.sections.append((name, addr, off, size))
        # position-independent code: `call x; x: pop ebx; add ebx, K` puts the GOT's address (.got.plt) in ebx, and
        # data is reached as [ebx + offset]
        self.got = next((a for n, a, _o, _s in self.sections if n == ".got.plt"), None)

    def section_of(self, va):
        for name, addr, _off, size in self.sections:
            if addr <= va < addr + size:
                return name
        return None

    def bytes_at(self, va, n):
        for _name, addr, off, size in self.sections:
            if addr <= va < addr + size:
                return self.raw[off + va - addr:off + min(va - addr + n, size)]
        return b""


def cstring(read, section_of, va, data_sections):
    """The printable C string at va (4+ characters), else None."""
    if section_of(va) not in data_sections:
        return None
    b = read(va, 200)
    s = b.split(b"\0")[0]
    if len(s) >= 4 and all(32 <= ch < 127 for ch in s):
        t = s.decode().replace("\\", "/")
        if t.endswith((".cpp", ".h")) and "/" in t:              # MSVC keeps the full path, GCC another one
            t = t.rsplit("/", 1)[1]
        return t.lower()
    return None


def scan(md, code, start, read, section_of, data_sections, got=None):
    """(strings, direct call targets in order) of one function's code. got: the value of ebx in PIC code."""
    strings, calls = [], []
    for ins in md.disasm(code, start):
        if ins.mnemonic == "call" and ins.operands and ins.operands[0].type == X.X86_OP_IMM:
            calls.append(ins.operands[0].imm & 0xFFFFFFFF)
            continue
        for op in ins.operands:
            v = None
            if op.type == X.X86_OP_IMM:
                v = op.imm & 0xFFFFFFFF
            elif op.type == X.X86_OP_MEM and op.mem.base == 0 and op.mem.index == 0:
                v = op.mem.disp & 0xFFFFFFFF
            elif got is not None and op.type == X.X86_OP_MEM and op.mem.base == X.X86_REG_EBX and op.mem.index == 0:
                v = (got + op.mem.disp) & 0xFFFFFFFF
            if v is not None and v > 0x10000:
                s = cstring(read, section_of, v, data_sections)
                if s:
                    strings.append(s)
    return strings, calls


def linux_functions(elf_path):
    out = subprocess.run(["nm", "-S", "--defined-only", "-C", elf_path], capture_output=True, text=True).stdout
    funcs = {}
    for line in out.splitlines():
        parts = line.split(" ", 3)
        if len(parts) == 4 and parts[2] in ("T", "t") and int(parts[1], 16) > 0:
            funcs.setdefault(int(parts[0], 16), (int(parts[1], 16), parts[3]))
    return funcs


def win_vtables(img, win):
    """Runs of 3+ dwords in .rdata that are all function starts: the executable's vtables (no names, no RTTI)."""
    out = {}
    if ".rdata" not in img.sections:
        return out
    lo, hi = img.sections[".rdata"]
    raw = img.bytes_at(lo, hi - lo)
    i = 0
    while i + 4 <= len(raw):
        j = i
        while j + 4 <= len(raw) and struct.unpack_from("<I", raw, j)[0] in win:
            j += 4
        if j - i >= 12:
            out[lo + i] = [struct.unpack_from("<I", raw, k)[0] for k in range(i, j, 4)]
        i = j + 4 if j > i else i + 4
    return out


def linux_vtables(elf_path, elf, lin):
    """_ZTV symbols: two header words (offset to top, typeinfo), then the slots."""
    out_ = subprocess.run(["nm", "-S", "--defined-only", elf_path], capture_output=True, text=True).stdout
    out = {}
    for line in out_.splitlines():
        parts = line.split()
        if len(parts) == 4 and parts[3].startswith("_ZTV"):
            addr, size = int(parts[0], 16), int(parts[1], 16)
            raw = elf.bytes_at(addr, size)
            words = [struct.unpack_from("<I", raw, k)[0] for k in range(8, len(raw) - 3, 4)]
            out[addr] = [w if w in lin else None for w in words]
    return out


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--elf", default=os.path.join(ROOT, "private", "linux-ref", "ShovelKnight32"))
    ap.add_argument("--lookup", help="print the name of one Windows address from names.json")
    a = ap.parse_args()
    if a.lookup:
        names = json.load(open(OUT))
        v = int(a.lookup, 16)
        print(names.get("0x%08x" % v, "(no name)"))
        return

    md = Cs(CS_ARCH_X86, CS_MODE_32)
    md.detail = True

    elf = Elf(a.elf)
    lfun = linux_functions(a.elf)
    lin = {}
    for addr, (size, name) in lfun.items():
        code = elf.bytes_at(addr, size)
        s, c = scan(md, code, addr, elf.bytes_at, elf.section_of, (".rodata", ".data"), elf.got)
        lin[addr] = (name, s, c)

    img = Image(os.path.join(DEFAULT_GAME, DEFAULT_EXE))
    funcs = json.load(open(os.path.join(ROOT, "private", "analysis", "functions.json")))["functions"]
    win = {}
    for f in funcs:
        code = img.bytes_at(f["start"], f["end"] - f["start"])
        s, c = scan(md, code, f["start"], img.bytes_at, img.section_of, (".rdata", ".data"))
        win[f["start"]] = (s, c)

    match = {}                                                    # windows address -> linux address
    taken = set()

    def pair(w, l):
        if w in match or l in taken:
            return False
        match[w] = l
        taken.add(l)
        return True

    # 1. the same set of strings, unique on both sides
    def keyed(table, get):
        by = defaultdict(list)
        for k, v in table.items():
            ss = get(v)
            if ss:
                by[frozenset(ss)].append(k)
        return by
    wk = keyed(win, lambda v: v[0])
    lk = keyed(lin, lambda v: v[1])
    for key, ws in wk.items():
        ls = lk.get(key)
        if len(ws) == 1 and ls and len(ls) == 1:
            pair(ws[0], ls[0])
    n1 = len(match)

    # 2. near string sets (Jaccard)
    index = defaultdict(set)
    for l, (_n, ss, _c) in lin.items():
        if l not in taken:
            for s in set(ss):
                index[s].add(l)
    for w, (ss, _c) in win.items():
        if w in match or len(set(ss)) < 2:
            continue
        cand = defaultdict(int)
        for s in set(ss):
            for l in index.get(s, ()):
                cand[l] += 1
        scored = []
        for l, inter in cand.items():
            if l in taken:
                continue
            union = len(set(ss) | set(lin[l][1]))
            scored.append((inter / union, l))
        scored.sort(reverse=True)
        if scored and scored[0][0] >= 0.75 and (len(scored) == 1 or scored[0][0] - scored[1][0] >= 0.15):
            pair(w, scored[0][1])
    n2 = len(match)

    # 3. calls in order (aligned on the callees already matched) and 4. vtables (slots of matched classes)
    def calls_round():
        found = 0
        for w, l in list(match.items()):
            wc, lc = [x for x in win[w][1] if x in win], [x for x in lin[l][2] if x in lin]
            if not wc or not lc:
                continue
            if len(wc) == len(lc):
                for cw, cl in zip(wc, lc):
                    found += pair(cw, cl)
                continue
            a_ = [("L", match[x]) if x in match else ("W", x) for x in wc]
            b_ = [("L", x) for x in lc]
            for tag, i1, i2, j1, j2 in difflib.SequenceMatcher(None, a_, b_, autojunk=False).get_opcodes():
                if tag == "replace" and i2 - i1 == j2 - j1:
                    for k in range(i2 - i1):
                        found += pair(wc[i1 + k], lc[j1 + k])
        return found

    wtables = win_vtables(img, win)
    ltables = linux_vtables(a.elf, elf, lin)

    def vtable_round():
        found = 0
        where = defaultdict(list)                                 # linux function -> (table, slot)
        for t, slots in ltables.items():
            for i, f in enumerate(slots):
                where[f].append((t, i))
        for wt, wslots in wtables.items():
            votes = defaultdict(int)
            for i, f in enumerate(wslots):
                if f in match:
                    for t, j in where.get(match[f], ()):
                        votes[(t, j - i)] += 1
            if not votes:
                continue
            best = sorted(votes.items(), key=lambda kv: -kv[1])
            (t, shift), n = best[0]
            if n < 2 or (len(best) > 1 and best[1][1] == n):
                continue
            lslots = ltables[t]
            for i, f in enumerate(wslots):
                j = i + shift
                if 0 <= j < len(lslots) and lslots[j] is not None:
                    found += pair(f, lslots[j])
        return found

    n_calls = n_vt = 0
    while True:
        c1 = calls_round()
        c2 = vtable_round()
        n_calls += c1
        n_vt += c2
        if not c1 and not c2:
            break
    n3 = len(match)

    names = {"0x%08x" % w: lin[l][0] for w, l in sorted(match.items())}
    json.dump(names, open(OUT, "w"), indent=0)
    print("linux functions with a name: %d, windows functions: %d" % (len(lin), len(win)))
    print("matched by strings: %d, + near strings: %d, + calls: %d, + vtables: %d -> %d named (%.1f%%)"
          % (n1, n2 - n1, n_calls, n_vt, n3, 100.0 * n3 / len(win)))
    print("->", os.path.relpath(OUT, ROOT))


if __name__ == "__main__":
    main()

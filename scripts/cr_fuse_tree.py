"""Apply the CR compare/branch fusion (ps3recomp/tools/ppu_crfuse.py, toolkit patch #81) to a
COPY of a lifted PPU tree, and report what it did.

    python scripts/cr_fuse_tree.py <src recomp dir> [<dst dir>] [--strict] [--files N] [--max-gap N]

Without <dst dir> it only measures (nothing is written). With it, every ppu_recomp_NNN.cpp is
rewritten into <dst dir> (the other files of the source dir are NOT copied: the build points at
<dst dir> through PORT_RECOMP_DIR, so copy the small files yourself or use --copy-rest).
Lifted .cpp are latin-1 with CRLF line endings: both are preserved.

Run with the venv python from anywhere (the script adds ps3recomp/tools to sys.path); not with -I.
Never write into work/<ID>/recomp while a build of that title is running.
"""
import argparse
import os
import re
import shutil
import sys
import time
from collections import Counter

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.normpath(os.path.join(HERE, "..", "..", "ps3recomp", "tools")))
import ppu_crfuse  # noqa: E402

FUNC_RE = re.compile(r"^void .*\bfunc_[0-9A-Fa-f]+\(ppu_context\* ctx\) \{$")


VERIFY = False
VERIFY_FAILS = []


def process_text(text, strict, max_gap, stats):
    lines = text.split("\n")
    out = []
    i = 0
    n = len(lines)
    nfun = 0
    while i < n:
        l = lines[i]
        out.append(l)
        i += 1
        if FUNC_RE.match(l.rstrip("\r")):
            j = i
            while j < n and lines[j].rstrip("\r") != "}":
                j += 1
            body = [x.rstrip("\r") for x in lines[i:j]]
            nfun += 1
            new = ppu_crfuse.fuse_function(body, strict=strict, stats=stats)
            if new is body:
                out.extend(lines[i:j])
            else:
                out.extend(x + "\r" for x in new)
                if VERIFY:
                    # the CR bits a function reads before writing them may only shrink: a
                    # deleted write that something still reads would show up as a new one
                    stats["verified functions"] += 1
                    grown = ppu_crfuse.entry_live(new) & ~ppu_crfuse.entry_live(body)
                    if grown:
                        stats["VERIFY FAILED functions"] += 1
                        if len(VERIFY_FAILS) < 20:
                            VERIFY_FAILS.append((l, grown))
            i = j
    stats["functions"] += nfun
    return "\n".join(out)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("src")
    ap.add_argument("dst", nargs="?")
    ap.add_argument("--strict", action="store_true")
    ap.add_argument("--files", type=int, default=0, help="only the first N ppu_recomp_*.cpp")
    ap.add_argument("--max-gap", type=int, default=0, help="(unused since v2, kept for old command lines)")
    ap.add_argument("--copy-rest", action="store_true", help="copy the non-ppu_recomp_NNN files too")
    ap.add_argument("--verify", action="store_true",
                    help="check that no function reads a CR bit before writing it that it did not before")
    a = ap.parse_args()
    global VERIFY
    VERIFY = a.verify

    names = sorted(f for f in os.listdir(a.src) if re.fullmatch(r"ppu_recomp_\d+\.cpp", f))
    if a.files:
        names = names[: a.files]
    if a.dst:
        os.makedirs(a.dst, exist_ok=True)
    stats = Counter()
    t0 = time.time()
    for k, name in enumerate(names):
        with open(os.path.join(a.src, name), "rb") as f:
            text = f.read().decode("latin-1")
        new = process_text(text, a.strict, a.max_gap, stats)
        if a.dst:
            with open(os.path.join(a.dst, name), "wb") as f:
                f.write(new.encode("latin-1"))
        stats["bytes_before"] += len(text)
        stats["bytes_after"] += len(new)
        print(f"[{k + 1}/{len(names)}] {name} {time.time() - t0:.0f}s fused={stats['fused']}", flush=True)
    if a.dst and a.copy_rest:
        for f in os.listdir(a.src):
            if f not in names and os.path.isfile(os.path.join(a.src, f)):
                shutil.copy2(os.path.join(a.src, f), os.path.join(a.dst, f))
    print()
    tot = stats["compares"]
    for key in sorted(stats):
        if key.startswith("bytes_"):
            continue
        v = stats[key]
        pct = f"  ({100.0 * v / tot:.1f}% of compares)" if tot and key != "functions" and key != "compares" else ""
        print(f"{key:44s} {v:9d}{pct}")
    print(f"bytes {stats['bytes_before']} -> {stats['bytes_after']}")
    for hdr, grown in VERIFY_FAILS:
        print(f"VERIFY FAILED: {hdr.strip()}  new exposed bits 0x{grown:08X}")


if __name__ == "__main__":
    main()

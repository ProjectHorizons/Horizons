#!/usr/bin/env python3
"""The branch counts of a hot list (prepare/gamelib/hot/<build id>.txt), which clang lays the hot functions out by.

usage: tools/profile/hot_profile.py <counts>... --hot prepare/gamelib/hot/<build id>.txt
Each <counts> file is one run on Windows of a library prepared with NX_GL_COUNT=1 (prepare/gamelib/hot_counts.c), played
with NX_COUNTS_OUT=<file>: play what players do (outside, a house, talking, shops, menus, the museum). Every run weighs
the same, however long. The counts follow each function's offset in the list: clang's hash of its control flow, then
one number per counter. They stay right for the functions a recompiler change leaves the control flow of; the others
are compiled without: count again after such a change.
"""
import argparse
import hashlib
import math
import struct
import sys

RECORD = struct.Struct("<QQQQQQI")  # LLVM's __llvm_profile_data up to NumCounters, 64 bytes with what follows
RECORD_SIZE = 64
MOST = 10**10  # the largest count written: with less, the branches of functions that rarely run all round to 1


def function_id(module, offset):
    name = f"{module}_{offset:08X}"
    return struct.unpack("<Q", hashlib.md5(f"_Z{len(name)}{name}RN2nx3CPUE".encode()).digest()[:8])[0]


def rounded(n):  # to three digits, 12345678 as 123e5; a branch that was taken stays above 0
    n = math.ceil(n)
    zeros = max(0, len(str(n)) - 3)
    return f"{round(n / 10**zeros)}e{zeros}" if zeros > 2 else str(n)


def read(path):  # {function id: (hash, counters)}
    data = open(path, "rb").read()
    parts, at = [], 0
    while at < len(data):
        address, size = struct.unpack_from("<QQ", data, at)
        parts.append((address, data[at + 16:at + 16 + size]))
        at += 16 + size
    (records_at, records), (counters_at, counters) = parts
    out, at = {}, 0
    while at + RECORD_SIZE <= len(records):
        name, control_flow, relative, _, _, _, n = RECORD.unpack_from(records, at)
        if not name:
            at += 8  # the marker before the records, padding
            continue
        first = (records_at + at + relative - counters_at) % 2**32
        out[name] = control_flow, struct.unpack_from(f"<{n}Q", counters, first)
        at += RECORD_SIZE
    return out


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("counts", nargs="+")
    ap.add_argument("--hot", required=True)
    a = ap.parse_args()
    runs = [read(p) for p in a.counts]
    totals = [sum(sum(c) for _, c in r.values()) for r in runs]
    with open(a.hot) as f:
        listed = [line.split()[:2] for line in f]
    merged = {}
    for module, offset in listed:
        key = function_id(module, int(offset, 16))
        seen = [(r[key], t) for r, t in zip(runs, totals) if key in r]
        if not seen:
            continue
        control_flow, counters = seen[0][0]
        if any(s[0] != control_flow for s, _ in seen):
            sys.exit("the runs are of different libraries")
        merged[module, offset] = control_flow, [sum(s[1][k] / t for s, t in seen) for k in range(len(counters))]
    most = max(max(c) for _, c in merged.values())
    ran = 0
    with open(a.hot, "w", newline="\n") as f:
        for module, offset in listed:
            control_flow, counters = merged.get((module, offset), (0, []))
            line = f"{module} {offset}"
            if any(counters):  # one that never ran says nothing about its branches
                ran += 1
                line += f" {control_flow} " + " ".join(rounded(c / most * MOST) for c in counters)
            f.write(line + "\n")
    print(f"{a.hot}: {len(listed)} functions, {ran} with counts")


if __name__ == "__main__":
    sys.exit(main())

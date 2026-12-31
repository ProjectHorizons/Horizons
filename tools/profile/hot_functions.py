#!/usr/bin/env python3
"""The hot list of a game (prepare/gamelib/hot/<build id>.txt): the functions seen running, built at -O2.

usage: tools/profile/hot_functions.py <samples.txt>... --out prepare/gamelib/hot/<build id>.txt
Each file is one scene or run, played on Windows with NX_SAMPLE=997 NX_SAMPLE_THREADS=g NX_SAMPLE_GAME=<file>
(runtime/src/diag/sampler.cpp): "<module> <offset in hex> <samples>" lines. Every function with a sample is taken: the rare
ones cost little to build and are what the slowest frames run.
The list holds offsets in the game, so a change to the recompiler does not touch it: make it again for another version
of the game, or when the profile of the game has changed, and give prepare/recomp/SOURCE a new ID with it: which file a
function is written to depends on the list.
The new list has no branch counts: tools/profile/hot_profile.py writes them again.
"""
import argparse
import collections
import sys


def read(path):
    hits = collections.Counter()
    with open(path) as f:
        for line in f:
            module, offset, n = line.split()
            hits[module, int(offset, 16)] += int(n)
    return hits


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("samples", nargs="+")
    ap.add_argument("--out", required=True)
    a = ap.parse_args()
    scenes = [read(p) for p in a.samples]
    for k, p in enumerate(a.samples):
        others = set().union(*scenes[:k], *scenes[k + 1:])
        seen = sum(n for f, n in scenes[k].items() if f in others)
        print(f"{p}: {len(scenes[k])} functions, {seen / sum(scenes[k].values()):.1%} of its time in the other files' too")
    chosen = set().union(*scenes)
    with open(a.out, "w", newline="\n") as f:
        f.writelines(f"{module} {offset:x}\n" for module, offset in sorted(chosen))
    print(f"{a.out}: {len(chosen)} functions")


if __name__ == "__main__":
    sys.exit(main())

#!/usr/bin/env python3
"""The function each indirect call of a game mostly calls (prepare/gamelib/calls/<build id>.txt): called by name.

usage: tools/profile/hot_calls.py <counts>... --out prepare/gamelib/calls/<build id>.txt
Each <counts> file is one run played with NX_CALL_COUNTS=<file> (runtime/src/core/loader.cpp) on a library prepared into a new
folder with NX_GL_COUNT=1, which has no such calls: play what players do. Every run weighs the same, however long.
A call is taken when it mostly goes to one function; the rest would only gain a wrong guess. Give prepare/recomp/SOURCE a
new ID with a new list: it changes the generated code.
"""
import argparse
import collections
import sys

MAIN = range(0x4000000000, 0x4010000000)
MOSTLY = 0.5  # of a call's calls
RARE = 1e-7  # of a run's calls: one in a few seconds


def read(path):  # {(call, function): share of the run's calls}, offsets in main
    calls = {}
    with open(path) as f:
        for line in f:
            back, function, n = line.split()
            calls[int(back, 16) - 4, int(function, 16)] = int(n)
    total = sum(calls.values())
    return {(c - MAIN.start, f - MAIN.start): n / total for (c, f), n in calls.items() if c in MAIN and f in MAIN}


def likely(runs):
    seen = collections.defaultdict(collections.Counter)
    for run in runs:
        for (call, function), share in run.items():
            seen[call][function] += share / len(runs)
    chosen = {}
    for call, functions in sorted(seen.items()):
        function, share = functions.most_common(1)[0]
        if share >= RARE and share >= MOSTLY * functions.total():
            chosen[call] = function
    return chosen


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("counts", nargs="+")
    ap.add_argument("--out", required=True)
    a = ap.parse_args()
    runs = [read(p) for p in a.counts]
    chosen = likely(runs)
    for path, run in zip(a.counts, runs):
        right = sum(share for (call, function), share in run.items() if chosen.get(call) == function)
        print(f"{path}: {right / sum(run.values()):.1%} of main's calls to main go to the function named")
    with open(a.out, "w", newline="\n") as f:
        f.writelines(f"{call:x} {function:x}\n" for call, function in chosen.items())
    print(f"{a.out}: {len(chosen)} calls")


if __name__ == "__main__":
    sys.exit(main())

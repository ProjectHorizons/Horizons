"""Find per-update float steps not scaled to the frame rate, from two runs of the float-store probe (acnh/fps_probe.cpp).

usage: fps_probe.py --build                      main recompiled with --probe-fstores into private/acnh/probe/gen, built
                                                 in private/acnh/build-probe (after tools/setup_acnh.py; ~16 min)
       fps_probe.py <totals at 30> <totals at 30*k> [--k 4] [--hooks acnh/hooks.txt] [--min-stores 300]

The runs: the probe build's acnh, the same scripted input (NX_HEADLESS, NX_INPUT_SCRIPT) at video.frame_rate 30 and at
30*k, NX_FSTORE_PROBE set to each one's totals file (NX_FSTORE_FROM: seconds to skip). Per store instruction
(pc, stores, own stores: those over its own store in the update before, how far those moved their values, their size):
- one that runs every update stores k times as often at 30*k; one that runs once per 1/30 s as often as at 30;
- one that keeps a field (most of its stores its own) and steps it: scaled to the rate, it moves the value 1/k as far
  per store; not scaled, as far as at 30.
Listed: stores at the every-update count ratio, mostly their own, that move as far per store as at 30 and move their
value by at most half its size (a step is small; a value worked out afresh, such as a random one, or one other code
clears in between is not), the largest movers first, with the hooks-file rules within 0x40 bytes before them.
"""
import argparse
import os
import shutil
import re
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))


def build():
    sys.path.insert(0, os.path.join(ROOT, "tools"))
    import setup_acnh as s
    env = s.msvc_env() if s.WIN else dict(os.environ)
    if s.WIN:
        env["PATH"] = os.path.join(s.T, f"llvm-{s.LLVM}", "bin") + os.pathsep + env["PATH"]
    tools = os.path.join(s.P, "venv", "Scripts" if s.WIN else "bin")
    exe = ".exe" if s.WIN else ""
    ninja, cmake = os.path.join(tools, "ninja" + exe), os.path.join(tools, "cmake" + exe)
    a, run = os.path.join(s.P, "acnh"), lambda cmd: subprocess.run(cmd, check=True, env=env, cwd=ROOT)
    run([ninja, "-C", os.path.join(s.P, "build", "recomp"), "acnh_recomp"])
    gen = os.path.join(a, "probe", "gen")
    for mod in ("sdk", "subsdk0"):  # no float steps of the game's: as setup made them
        shutil.copytree(os.path.join(a, "gen", mod), os.path.join(gen, mod), dirs_exist_ok=True)
    run([os.path.join(s.P, "build", "recomp", "acnh_recomp" + exe), os.path.join(a, "exefs", "main"),
         os.path.join(gen, "main"), "--name", "main", "--base", "0x4000000000", "--jobs", str(os.cpu_count()),
         "--hooks", os.path.join(ROOT, "acnh", "hooks.txt"), "--probe-fstores"])
    b = os.path.join(a, "build-probe")
    if not os.path.exists(os.path.join(b, "build.ninja")):  # the main build's settings, another generated code
        cache = dict(l.split("=", 1) for l in open(os.path.join(a, "build", "CMakeCache.txt"), encoding="utf-8")
                     if "=" in l and not l.startswith(("#", "//")))
        keep = ("CMAKE_C_COMPILER:", "CMAKE_CXX_COMPILER:", "CMAKE_PREFIX_PATH:", "NX_VULKAN_INCLUDE:")
        run([cmake, "-S", ROOT, "-B", b, "-G", "Ninja", f"-DCMAKE_MAKE_PROGRAM={ninja}", "-DCMAKE_BUILD_TYPE=Release",
             f"-DNX_GEN_DIR={gen}"] + [f"-D{k.split(':')[0]}={v.strip()}" for k, v in cache.items() if k.startswith(keep)])
    run([ninja, "-C", b, "acnh"])
    print(f"built {os.path.join(b, 'acnh' + exe)}")


def load(path):
    out = {}
    for line in open(path, encoding="utf-8"):
        if line.startswith("#") or not line.strip():
            continue
        pc, n, own, moved, size = line.split()
        out[int(pc, 16)] = (int(n), int(own), float(moved), float(size))
    return out


def ruled(hooks):
    rules = []
    for line in open(hooks, encoding="utf-8"):
        w = line.split("#")[0].split()
        # shortcut: lines by a state's or a class's name are left out; states.txt and vtables.txt have their addresses
        if len(w) > 1 and re.fullmatch("[0-9a-f]+", w[0]):
            rules.append((int(w[0], 16), " ".join(w[1:])))
    return rules


def main():
    if sys.argv[1:] == ["--build"]:
        return build()
    ap = argparse.ArgumentParser()
    ap.add_argument("base")
    ap.add_argument("fast")
    ap.add_argument("--k", type=int, default=4)
    ap.add_argument("--hooks", default=os.path.join(ROOT, "acnh", "hooks.txt"))
    ap.add_argument("--min-stores", type=int, default=300, help="stores at 30, fewer are noise")
    a = ap.parse_args()
    base, fast = load(a.base), load(a.fast)
    rules = ruled(a.hooks)
    rows = []
    for pc, (n0, o0, m0, z0) in base.items():
        if pc not in fast or n0 < a.min_stores or not m0:
            continue
        n1, o1, m1, z1 = fast[pc]
        count = n1 / n0
        if abs(count / a.k - 1) > 0.2 or o0 < 0.8 * n0 or o1 < 0.8 * n1:
            continue
        per = (m1 / o1) / (m0 / o0)
        if per < 0.6:
            continue
        rel = m0 / z0 if z0 else float("inf")
        if rel > 0.5:  # worked out afresh, cleared by other code in between (0 before each store) or not a float
            continue
        near = [f"{r:x} {t}" for r, t in rules if pc - 0x40 <= r <= pc]
        rows.append((m1, pc, count, per, rel, n0, near))
    print(f"{len(base)} stores at 30, {len(rows)} every update, keeping a field and not scaled")
    print("pc        count  per-store  move/size  stores@30  rules before it")
    for m1, pc, count, per, rel, n0, near in sorted(rows, reverse=True):
        print(f"{pc:<9x} {count:5.2f}  {per:8.2f}  {rel:9.3g}  {n0:9d}  {'; '.join(near)}")


if __name__ == "__main__":
    main()

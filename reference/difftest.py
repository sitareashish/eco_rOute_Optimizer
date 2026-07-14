#!/usr/bin/env python3
"""Cross-language differential test: C++ femto_replay vs Python reference."""
import argparse
import os
import subprocess
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from gen_stream import generate            # noqa: E402
from femto_reference import match_stream   # noqa: E402


def run_case(binary, seed, n):
    events = generate(n=n, seed=seed)
    text = "\n".join(events) + "\n"
    proc = subprocess.run([binary], input=text, capture_output=True, text=True)
    if proc.returncode != 0:
        print(f"[seed {seed}] C++ replay crashed:\n{proc.stderr}")
        return False
    cpp = [l for l in proc.stdout.splitlines() if l.strip()]
    py = match_stream(events)
    if cpp == py:
        return True
    print(f"[seed {seed}] MISMATCH: cpp={len(cpp)} trades, py={len(py)} trades")
    for i, (a, b) in enumerate(zip(cpp, py)):
        if a != b:
            print(f"  first diff at line {i}: cpp='{a}'  py='{b}'")
            break
    return False


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--binary", default="build/femto_replay")
    ap.add_argument("--cases", type=int, default=50)
    ap.add_argument("--events", type=int, default=5000)
    args = ap.parse_args()
    if not os.path.exists(args.binary):
        print(f"binary not found: {args.binary} (build it first)")
        sys.exit(2)
    ok = 0
    for seed in range(args.cases):
        if run_case(args.binary, seed, args.events):
            ok += 1
    print(f"\n{ok}/{args.cases} cases matched byte-for-byte.")
    sys.exit(0 if ok == args.cases else 1)


if __name__ == "__main__":
    main()

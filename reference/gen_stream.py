#!/usr/bin/env python3
"""Deterministic random order-stream generator for differential testing."""
import argparse
import random
import sys


def generate(n=2000, seed=0, cancel_prob=0.2, market_prob=0.1,
             price_center=10000, price_radius=20, max_qty=50):
    rng = random.Random(seed)
    events = []
    live = []            # ids submitted so far (cancel targets)
    next_id = 1
    ts = 1
    for _ in range(n):
        if live and rng.random() < cancel_prob:
            events.append(f"C,{rng.choice(live)}")
        else:
            oid = next_id
            next_id += 1
            side = "B" if rng.random() < 0.5 else "S"
            if rng.random() < market_prob:
                otype, price = "M", 0
            else:
                otype = "L"
                price = price_center + rng.randint(-price_radius, price_radius)
            qty = rng.randint(1, max_qty)
            events.append(f"N,{oid},{side},{price},{qty},{ts},{otype}")
            live.append(oid)
            ts += 1
    return events


if __name__ == "__main__":
    ap = argparse.ArgumentParser()
    ap.add_argument("--n", type=int, default=2000)
    ap.add_argument("--seed", type=int, default=0)
    args = ap.parse_args()
    sys.stdout.write("\n".join(generate(n=args.n, seed=args.seed)))
    sys.stdout.write("\n")

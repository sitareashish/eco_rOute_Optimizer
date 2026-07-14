#!/usr/bin/env python3
"""Obviously-correct, dependency-free reference matcher for Femto.

Reads events (CSV) from stdin, writes the trade tape (CSV) to stdout.
Performance is irrelevant -- this is the oracle we diff the C++ engine against.

  N,<id>,<B|S>,<price>,<qty>,<ts>,<L|M>   -> submit
  C,<id>                                   -> cancel
  trade out: <aggressor_id>,<resting_id>,<price>,<qty>,<B|S>
"""
import sys


def match_stream(events):
    bids = {}   # price -> list[[id, remaining]]  (index 0 == oldest, FIFO)
    asks = {}
    index = {}  # id -> (side, price)  for resting orders only
    tape = []

    def best(book, opp_side):
        # opp_side is the side of the RESTING book we are hitting.
        return max(book) if opp_side == "B" else min(book)

    def submit(oid, side, price, qty, otype):
        remaining = qty
        opp = asks if side == "B" else bids
        opp_side = "S" if side == "B" else "B"
        while remaining > 0 and opp:
            bp = best(opp, opp_side)
            if otype != "M":
                crosses = (price >= bp) if side == "B" else (price <= bp)
                if not crosses:
                    break
            level = opp[bp]
            resting = level[0]                 # oldest at this price
            fill = min(remaining, resting[1])
            tape.append(f"{oid},{resting[0]},{bp},{fill},{side}")
            remaining -= fill
            resting[1] -= fill
            if resting[1] == 0:
                index.pop(resting[0], None)
                level.pop(0)
                if not level:
                    del opp[bp]
        if remaining > 0 and otype == "L":
            own = bids if side == "B" else asks
            own.setdefault(price, []).append([oid, remaining])
            index[oid] = (side, price)

    def cancel(oid):
        info = index.pop(oid, None)
        if info is None:
            return
        side, price = info
        book = bids if side == "B" else asks
        level = book.get(price)
        if not level:
            return
        for i, o in enumerate(level):
            if o[0] == oid:
                level.pop(i)
                break
        if not level:
            del book[price]

    for line in events:
        line = line.strip()
        if not line:
            continue
        parts = line.split(",")
        if parts[0] == "C":
            cancel(int(parts[1]))
        else:
            _, sid, side, price, qty, _ts, otype = parts
            submit(int(sid), side, int(price), int(qty), otype)
    return tape


if __name__ == "__main__":
    out = match_stream(sys.stdin.read().splitlines())
    sys.stdout.write("\n".join(out))
    if out:
        sys.stdout.write("\n")

#!/usr/bin/env python3
"""Decode LaneLedger Wokwi VCD edge events (timestamps in ns)."""
from bisect import bisect_right
from pathlib import Path
from statistics import median
import argparse
import collections
import json

NAMES = "uart scl sda trig_a echo_a trig_b echo_b adc".split()
IDLE = dict(zip(NAMES, (1, 1, 1, 0, 0, 0, 0, 0)))


def parse(path):
    nets = {}
    events = {k: [] for k in NAMES}
    t = 0
    for line in path.read_text().splitlines():
        if line.startswith("$timescale") and "1ns" not in line:
            raise ValueError("expected 1ns timescale")
        if line.startswith("$var wire"):
            _, _, _, code, name, *_ = line.split()
            nets[code] = NAMES[int(name[1:])]
        if line.startswith("#"):
            t = int(line[1:])
        if line[:1] in ("0", "1") and line[1:] in nets:
            signal = nets[line[1:]]
            val = int(line[0])
            previous = events[signal][-1][1] if events[signal] else IDLE[signal]
            if val != previous:
                events[signal].append((t, val))
    return events


def at(rows, t, idle):
    i = bisect_right(rows, (t, 1)) - 1
    return rows[i][1] if i >= 0 else idle


def pulses(rows):
    high = None
    for t, level in rows:
        if level:
            high = t
        elif high is not None:
            if t > high:
                yield high, t
            high = None


def i2c(rows):
    changes = sorted((t, signal, v) for signal in ("scl", "sda") for t, v in rows[signal])
    state = {"scl": 1, "sda": 1}
    active = False
    items, phases, rates = [], [], []
    rise = previous_rise = None
    for t, signal, v in changes:
        old = state[signal]
        state[signal] = v
        if signal == "sda" and state["scl"] and old != v and (rise is None or t-rise>1000):
            if v == 0:
                if active:
                    phases.append(items)
                else:
                    start = t
                    phases = []
                items, bits, rise, previous_rise = [], [], None, None
                active = True
            elif active:
                phases.append(items)
                if any(phases):
                    yield {"start_ns": start, "stop_ns": t, "phases": phases,
                           "scl_khz": round(1000000 / median(rates), 3) if rates else None}
                rates = []
                active = False
                rise = None
        elif active and signal == "scl" and v and not old:
            if previous_rise is not None and 1000 < t-previous_rise < 2000000:
                rates.append(t-previous_rise)
            rise = previous_rise = t
        elif active and signal == "scl" and not v and old and rise is not None:
            sample_at = (rise + t) // 2
            bits.append((sample_at, at(rows["sda"],sample_at,1)))
            rise = None
            if len(bits) == 9:
                byte = sum(v << (7-i) for i, (_, v) in enumerate(bits[:8]))
                items.append({"hex": f"{byte:02X}", "ack": not bits[-1][1],
                              "samples_ns": [edge for edge, _ in bits]})
                bits = []

def uart(rows):
    bit = 1_000_000_000 / 115200
    data = bytearray()
    valid_after = 0
    for t, level in rows:
        if level or t < valid_after or not at(rows, t + 9.5*bit, 1):
            continue
        data.append(sum(at(rows, t+(1.5+i)*bit, 1) << i for i in range(8)))
        valid_after = t+9.75*bit
    return data.decode("ascii", errors="replace")


def spaced(values):
    return [round((b-a)/1000000, 6) for a, b in zip(values, values[1:])]


def stats(values):
    return {"n":len(values), "min":min(values), "median":median(values), "max":max(values)} if values else {"n":0}


def main():
    p = argparse.ArgumentParser()
    p.add_argument("capture", type=Path)
    p.add_argument("output", type=Path)
    args = p.parse_args()
    rows = parse(args.capture)
    txns = list(i2c(rows))
    widths = {k: list(pulses(rows[k])) for k in NAMES[3:]}
    summary = {k: {"width_us":stats([(b-a)/1000 for a,b in edges]),
                   "period_ms":stats(spaced([a for a,_ in edges]))} for k,edges in widths.items()}
    summary["alternating_trigger_period_ms"] = stats(spaced(sorted(a for key in ("trig_a","trig_b") for a,_ in widths[key])))
    for side in ("a","b"):
        tr = [a for a,_ in widths["trig_"+side]]
        ech = [a for a,_ in widths["echo_"+side]]
        delay = []
        for t in tr:
            index = bisect_right(ech,t)
            if index < len(ech) and ech[index]-t < 30000000:
                delay.append((ech[index]-t)/1000)
        summary["echo_"+side]["from_trigger_us"] = stats(delay)
    args.output.mkdir(parents=True, exist_ok=True)
    (args.output/"decoded-uart.log").write_text(uart(rows["uart"]))
    (args.output/"decoded-i2c.json").write_text(json.dumps(txns,indent=2)+"\n")
    with (args.output/"decoded-i2c.txt").open("w") as f:
        for txn in txns:
            desc = " Sr ".join(" ".join(v["hex"]+("+" if v["ack"] else "-") for v in phase) for phase in txn["phases"])
            f.write(f'{txn["start_ns"]:12} ns {((txn["stop_ns"]-txn["start_ns"])/1000):8.3f} us: S {desc} P\n')
    (args.output/"timings.json").write_text(json.dumps(summary,indent=2)+"\n")
    print(json.dumps(summary,indent=2))


if __name__ == "__main__":
    main()

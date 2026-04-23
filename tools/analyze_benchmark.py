#!/usr/bin/env python3
"""
Analyze final_benchmark CSV output.
Usage: python3 analyze_benchmark.py /tmp/bench_long.txt
"""
import sys
import re

def parse(path):
    hardcoded = []
    honest = []
    with open(path) as f:
        for line in f:
            line = line.strip()
            if line.startswith("hardcoded,"):
                hardcoded.append(line)
            elif line.startswith("honest,"):
                honest.append(line)
    return hardcoded, honest

def extract(line):
    parts = line.split(",")
    return {
        "final_pop": float(parts[1]),
        "final_pop_sd": float(parts[2]),
        "mean_pop": float(parts[3]),
        "survival": float(parts[5]),
        "births": float(parts[7]),
        "deaths": float(parts[9]),
        "fitness": float(parts[11]),
        "mem_bear": float(parts[13]),
        "max_gen": float(parts[15]),
    }

def main():
    path = sys.argv[1] if len(sys.argv) > 1 else "/tmp/bench_long.txt"
    hc_lines, hn_lines = parse(path)
    if not hc_lines or not hn_lines:
        print("No results found yet.")
        return

    hc = extract(hc_lines[0])
    hn = extract(hn_lines[0])

    print("=" * 60)
    print("BENCHMARK ANALYSIS")
    print("=" * 60)
    for key in ["final_pop", "mean_pop", "survival", "births", "deaths", "fitness", "mem_bear", "max_gen"]:
        h = hc[key]
        n = hn[key]
        delta = n - h
        pct = (delta / h * 100) if h != 0 else 0
        print(f"{key:12s}: hardcoded={h:10.2f}  honest={n:10.2f}  delta={delta:+8.2f} ({pct:+5.1f}%)")
    print("=" * 60)

if __name__ == "__main__":
    main()

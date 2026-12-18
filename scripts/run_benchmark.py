"""Run methods on benchmark instances and write one CSV row per run, every roster scored by the Python checker.

    python scripts/run_benchmark.py --methods tabu,hill,greedy --instances 1-19 --time 20 --seeds 1 \\
        --out results/m3_tabu_20s.csv
    python scripts/run_benchmark.py --methods cpsat --instances 1 --time 60 --workers 4 --out results/m3_cpsat.csv

Fails (exit 1) if any roster's score from the solver differs from the checker's.
"""

from __future__ import annotations

import argparse
import os
import sys
from pathlib import Path

from benchlib import DATA, ROOT, Job, instance_range, run_all, write_csv


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("--methods", default="tabu", help="comma list of greedy, hill, tabu, cpsat")
    ap.add_argument("--instances", default="1-6")
    ap.add_argument("--time", type=float, default=10.0)
    ap.add_argument("--seeds", default="1", help="comma list or a count like 5 for seeds 1..5")
    ap.add_argument("--workers", type=int, default=1, help="CP-SAT workers")
    ap.add_argument("--cpsat-memory-mb", type=int, default=0, help="CP-SAT memory limit in MB (0: its default)")
    ap.add_argument("--parallel", type=int, help="jobs at once (default: one per core; CP-SAT: cores // workers)")
    ap.add_argument("--roster", default=str(ROOT / "build" / "release" / "roster"))
    ap.add_argument("--data", type=Path, default=DATA)
    ap.add_argument("--out", type=Path, required=True)
    args = ap.parse_args()

    seeds = [int(s) for s in args.seeds.split(",")] if "," in args.seeds else list(range(1, int(args.seeds) + 1))
    names = instance_range(args.instances)
    methods = args.methods.split(",")
    rows = []
    heuristics = [m for m in methods if m != "cpsat"]
    jobs = [
        Job(name, m, args.time, seed=s if m != "greedy" else 1)
        for name in names
        for m in heuristics
        for s in (seeds if m != "greedy" else [1])
    ]
    rows += run_all(jobs, args.roster, args.parallel, args.data)
    if "cpsat" in methods:  # CP-SAT uses its own workers, so only as many runs overlap as there are spare cores
        extra = ("--memory-mb", str(args.cpsat_memory_mb)) if args.cpsat_memory_mb else ()
        cp = [Job(name, "cpsat", args.time, seed=0, workers=args.workers, args=extra) for name in names]
        rows += run_all(cp, args.roster, max(1, (os.cpu_count() or 1) // args.workers), args.data)

    for r in rows:
        print(
            f"{r['instance']:11} {r['method']:6} seed {r['seed']:>2} objective {r['objective']!s:>7} "
            f"legal {r['legal']} gap {r['gap_pct']!s:>7}% {r['status']} bound {r['bound']}"
        )
    write_csv(rows, args.out)
    bad = [r for r in rows if r["scores_match"] == 0 or str(r["status"]).startswith("error")]
    for r in bad:
        print("MISMATCH or ERROR:", r, file=sys.stderr)
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())

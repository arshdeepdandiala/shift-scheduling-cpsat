"""Tune the tabu search on instances 1-6 only, one parameter at a time around the defaults.

The other 18 instances are never used for tuning, so the results reported on them are not fitted to them. Each
setting is run on instances 1-6 with two seeds; settings are ranked by the number of runs without a legal roster,
then by the mean gap to the best known value.

    python scripts/tune.py --time 10 --out results/tuning.csv
"""

from __future__ import annotations

import argparse
import statistics
import sys
from pathlib import Path

from benchlib import DATA, ROOT, Job, instance_range, run_all, write_csv

# Each entry: label and the --set arguments it changes from the defaults in solver/include/roster/tabu.hpp.
SETTINGS: list[tuple[str, tuple[str, ...]]] = [
    ("default", ()),
    ("candidates=50", ("candidates=50",)),
    ("candidates=400", ("candidates=400",)),
    ("candidates=1000", ("candidates=1000",)),
    ("tenure=short", ("tenure_min=0.05", "tenure_max=0.15")),
    ("tenure=long", ("tenure_min=0.3", "tenure_max=0.7")),
    ("penalty_step=0.05", ("penalty_step=0.05",)),
    ("penalty_step=0.4", ("penalty_step=0.4",)),
    ("stall_limit=1000", ("stall_limit=1000",)),
    ("stall_limit=15000", ("stall_limit=15000",)),
    ("replan_share=0.25", ("replan_share=0.25",)),
    ("replan_share=0.75", ("replan_share=0.75",)),
    ("replan_staff=1", ("replan_staff=1",)),
    ("replan_staff=6", ("replan_staff=6",)),
    ("share_pair=0.4", ("share_change=0.15", "share_pair=0.4", "share_swap=0.25")),
]


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("--time", type=float, default=10.0)
    ap.add_argument("--seeds", type=int, default=2)
    ap.add_argument("--instances", default="1-6")
    ap.add_argument("--roster", default=str(ROOT / "build" / "release" / "roster"))
    ap.add_argument("--data", type=Path, default=DATA)
    ap.add_argument("--out", type=Path, required=True)
    args = ap.parse_args()

    jobs = []
    for label, sets in SETTINGS:
        extra = tuple(a for s in sets for a in ("--set", s))
        jobs += [
            Job(name, "tabu", args.time, seed=s, config=label, args=extra)
            for name in instance_range(args.instances)
            for s in range(1, args.seeds + 1)
        ]
    rows = run_all(jobs, args.roster, data=args.data)
    write_csv(rows, args.out)

    summary = []
    for label, _ in SETTINGS:
        mine = [r for r in rows if r["config"] == label]
        illegal = sum(1 for r in mine if not r["legal"])
        gaps = [float(r["gap_pct"]) for r in mine if r["legal"]]
        summary.append((illegal, statistics.mean(gaps) if gaps else float("inf"), label))
    print(f"{'setting':20} {'no legal roster':>16} {'mean gap %':>11}")
    for illegal, gap, label in sorted(summary):
        print(f"{label:20} {illegal:>16} {gap:>11.2f}")
    return 1 if any(r["scores_match"] == 0 for r in rows) else 0


if __name__ == "__main__":
    sys.exit(main())

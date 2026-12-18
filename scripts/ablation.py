"""Switch off one part of the tabu search at a time and measure what each part is worth.

Runs the full search and six variants, each missing one part, on the same instances and seeds. Instances 7-15 are
used because the tuning saw only 1-6, and these nine run from medium to hard.

    python scripts/ablation.py --instances 7-15 --time 120 --seeds 3 --out ablation.csv
"""

from __future__ import annotations

import argparse
import sys
from pathlib import Path

from benchlib import DATA, ROOT, Job, instance_range, run_all, write_csv

# Each entry: label and the command-line arguments that switch the part off.
PARTS: list[tuple[str, tuple[str, ...]]] = [
    ("full search", ()),
    ("no tabu memory", ("--set", "tenure_min=0", "--set", "tenure_max=0", "--set", "tenure_add=0")),
    ("no block swaps (N3)", ("--no-blocks",)),
    ("no cover moves (N4)", ("--no-pairs",)),
    ("no re-planning (N5)", ("--no-replans",)),
    ("fixed penalties", ("--fixed-penalties",)),
    ("no restarts", ("--no-restarts",)),
]


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("--instances", default="7-15")
    ap.add_argument("--time", type=float, default=120.0)
    ap.add_argument("--seeds", type=int, default=3)
    ap.add_argument("--roster", default=str(ROOT / "build" / "release" / "roster"))
    ap.add_argument("--data", type=Path, default=DATA)
    ap.add_argument("--out", type=Path, required=True)
    args = ap.parse_args()

    jobs = [
        Job(name, "tabu", args.time, seed=s, config=label, args=extra)
        for label, extra in PARTS
        for name in instance_range(args.instances)
        for s in range(1, args.seeds + 1)
    ]
    rows = run_all(jobs, args.roster, data=args.data)
    for r in rows:
        print(
            f"{r['instance']:11} {r['config']:22} seed {r['seed']} objective {r['objective']!s:>7} legal {r['legal']}"
        )
    write_csv(rows, args.out)
    bad = [r for r in rows if r["scores_match"] == 0 or str(r["status"]).startswith("error")]
    for r in bad:
        print("MISMATCH or ERROR:", r, file=sys.stderr)
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())

"""Cross-check the C++ scorer against the Python checker on the real benchmark files.

1. Every published solution: `roster evaluate` must report the objective in the file name and call it legal.
2. Greedy and hill climbing on instances 1 to 12: the roster each writes is scored again by the Python checker, and the
   objective and legality must match what the C++ program printed. Rule breaks are allowed (greedy often breaks rules)
   but are counted in the table.

Needs the benchmark files (python data/get_curtois.py) and a built `roster` binary.

    python scripts/crosscheck.py --roster build/release/roster --time 2 --out results/m2_crosscheck.csv
"""

from __future__ import annotations

import argparse
import csv
import re
import subprocess
import sys
import tempfile
from pathlib import Path

from shiftsched.checker import check
from shiftsched.instance import read_instance
from shiftsched.roster import read_roster_xml

ROOT = Path(__file__).resolve().parents[1]
SOLUTION = re.compile(r"^(Instance\d+)\.Solution\.(\d+)\.roster$")
SUMMARY = re.compile(r"objective (\d+) \[(legal|BREAKS RULES)\]")
LINE = re.compile(r"(\w+)=(\S+)")


def run(cmd: list[str]) -> subprocess.CompletedProcess[str]:
    return subprocess.run(cmd, capture_output=True, text=True, check=False)


def published(binary: str, data: Path) -> list[str]:
    errors = []
    paths = sorted(p for p in (data / "solutions").glob("*.roster") if SOLUTION.match(p.name))
    for path in paths:
        name, value = SOLUTION.match(path.name).groups()
        out = run([binary, "evaluate", str(data / "instances" / f"{name}.txt"), str(path)])
        m = SUMMARY.search(out.stdout)
        if out.returncode != 0 or not m or int(m.group(1)) != int(value) or m.group(2) != "legal":
            errors.append(f"{path.name}: C++ says {out.stdout.strip() or out.stderr.strip()}")
    print(f"published solutions: {len(paths) - len(errors)} of {len(paths)} scored as published by the C++ scorer")
    if len(paths) < 24:
        errors.append(f"only {len(paths)} published solutions found")
    return errors


def searches(binary: str, data: Path, instances: list[int], seconds: float, out_csv: Path | None) -> list[str]:
    errors, rows = [], []
    with tempfile.TemporaryDirectory() as tmp:
        for k in instances:
            name = f"Instance{k}"
            inst_path = data / "instances" / f"{name}.txt"
            inst = read_instance(inst_path)
            for method in ("greedy", "hill"):
                xml = Path(tmp) / f"{name}.{method}.roster"
                cmd = [binary, "solve", str(inst_path), "--method", method, "--time", str(seconds), "--out", str(xml)]
                out = run(cmd)
                if out.returncode != 0:
                    errors.append(f"{name} {method}: {out.stderr.strip()}")
                    continue
                cpp = dict(LINE.findall(out.stdout.splitlines()[0]))
                rep = check(inst, read_roster_xml(xml, inst))
                same = int(cpp["objective"]) == rep.objective and (cpp["legal"] == "1") == rep.feasible
                if not same:
                    errors.append(f"{name} {method}: C++ {cpp['objective']}/{cpp['legal']}, checker {rep.summary()}")
                rows.append(
                    {
                        "instance": name,
                        "method": method,
                        "seconds_limit": seconds,
                        "objective": rep.objective,
                        "legal": int(rep.feasible),
                        "rule_breaks": len(rep.violations),
                        "moves": cpp["moves"],
                        "scores_match": int(same),
                    }
                )
                print(
                    f"{name:11} {method:6} objective {rep.objective:>7} legal {int(rep.feasible)} "
                    f"breaks {len(rep.violations):>3} match {int(same)}"
                )
    if out_csv and rows:
        out_csv.parent.mkdir(parents=True, exist_ok=True)
        with out_csv.open("w", newline="") as f:
            w = csv.DictWriter(f, fieldnames=list(rows[0]))
            w.writeheader()
            w.writerows(rows)
    return errors


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("--roster", default=str(ROOT / "build" / "release" / "roster"), help="path to the C++ binary")
    ap.add_argument("--data", type=Path, default=ROOT / "data" / "curtois")
    ap.add_argument("--instances", default="1-12", help="range like 1-12 or a list like 1,3,7")
    ap.add_argument("--time", type=float, default=2.0, help="hill climbing seconds per instance")
    ap.add_argument("--out", type=Path, help="CSV of the search results")
    args = ap.parse_args()

    if "-" in args.instances:
        lo, hi = map(int, args.instances.split("-"))
        ks = list(range(lo, hi + 1))
    else:
        ks = [int(x) for x in args.instances.split(",")]

    errors = published(args.roster, args.data) + searches(args.roster, args.data, ks, args.time, args.out)
    for e in errors:
        print("MISMATCH", e, file=sys.stderr)
    return 1 if errors else 0


if __name__ == "__main__":
    sys.exit(main())

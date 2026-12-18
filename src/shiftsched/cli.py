"""Command line.

    shiftsched check --instance Instance1.txt --roster Instance1.Solution.607.roster
    shiftsched cpsat --instance Instance1.txt --time 120 --workers 4 --out Instance1.cpsat.roster

`cpsat` prints one line of key=value pairs in the same form as the C++ `roster solve`, then the checker's summary.
"""

from __future__ import annotations

import argparse

from shiftsched.checker import check
from shiftsched.instance import read_instance
from shiftsched.roster import read_roster_xml, write_roster_xml


def main(argv: list[str] | None = None) -> int:
    p = argparse.ArgumentParser(prog="shiftsched")
    sub = p.add_subparsers(dest="command", required=True)
    c = sub.add_parser("check", help="score a roster and list any broken hard rule")
    c.add_argument("--instance", required=True)
    c.add_argument("--roster", required=True)
    c.add_argument("--fairness", type=int, default=0, help="weight per 0.01 unpopular shifts of spread (business case)")
    s = sub.add_parser("cpsat", help="solve with OR-Tools CP-SAT and score the roster with the checker")
    s.add_argument("--instance", required=True)
    s.add_argument("--time", type=float, default=120.0, help="time limit in seconds")
    s.add_argument("--workers", type=int, default=4, help="CP-SAT search workers")
    s.add_argument("--seed", type=int, default=0)
    s.add_argument("--fairness", type=int, default=0, help="weight per 0.01 unpopular shifts of spread (business case)")
    s.add_argument("--hint", help="a roster in the benchmark's XML format to start the search from")
    s.add_argument("--memory-mb", type=int, default=0, help="stop the search at this much memory (0: CP-SAT's default)")
    s.add_argument("--out", help="write the roster here in the benchmark's XML format")
    args = p.parse_args(argv)

    if args.command == "check":
        inst = read_instance(args.instance)
        rep = check(inst, read_roster_xml(args.roster, inst), args.fairness)
        print(rep.summary())
        for line in rep.violations:
            print("  " + line)
        return 0 if rep.feasible else 1
    if args.command == "cpsat":
        from shiftsched.cpsat import solve_cpsat  # imported here so `check` works without loading OR-Tools

        inst = read_instance(args.instance)
        hint = read_roster_xml(args.hint, inst) if args.hint else None
        res = solve_cpsat(
            inst,
            time_limit=args.time,
            workers=args.workers,
            seed=args.seed,
            fairness=args.fairness,
            hint=hint,
            memory_mb=args.memory_mb,
        )
        objective = "" if res.objective is None else res.objective
        bound = "" if res.bound is None else round(res.bound)
        print(
            f"instance={inst.name} method=cpsat workers={args.workers} seed={args.seed} objective={objective} "
            f"legal={int(res.feasible)} status={res.status} bound={bound} seconds={res.seconds:.3f}"
        )
        if res.report is None:
            print("no roster found")
            return 1
        print(res.report.summary())
        if args.out:
            write_roster_xml(res.roster, args.out, inst.name)
        return 0 if res.feasible else 1
    return 2


if __name__ == "__main__":
    raise SystemExit(main())

"""Command line: `shiftsched check --instance Instance1.txt --roster Instance1.Solution.607.roster`."""

from __future__ import annotations

import argparse

from shiftsched.checker import check
from shiftsched.instance import read_instance
from shiftsched.roster import read_roster_xml


def main(argv: list[str] | None = None) -> int:
    p = argparse.ArgumentParser(prog="shiftsched")
    sub = p.add_subparsers(dest="command", required=True)
    c = sub.add_parser("check", help="score a roster and list any broken hard rule")
    c.add_argument("--instance", required=True)
    c.add_argument("--roster", required=True)
    args = p.parse_args(argv)

    if args.command == "check":
        inst = read_instance(args.instance)
        rep = check(inst, read_roster_xml(args.roster, inst))
        print(rep.summary())
        for line in rep.violations:
            print("  " + line)
        return 0 if rep.feasible else 1
    return 2


if __name__ == "__main__":
    raise SystemExit(main())

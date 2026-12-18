"""Write the synthetic fulfilment centre used by the business case (docs/plan.md sections 1 and 2.4).

No employer data: every number below is made up and seeded, so the same seed always gives the same file. The output
is a benchmark-format instance (the format of the Curtois and Qu files) with the two business-case sections added:
SECTION_SHIFT_TIMES and SECTION_ONTARIO.

The centre:
- 4 weeks from a Monday; three 8-hour shifts a day: day 07:00-15:00, evening 15:00-23:00, night 23:00-07:00.
- 40 staff: 28 full-time (16 to 20 shifts in the 4 weeks) and 12 part-time (8 to 10 shifts). 6 full-time staff do
  not work nights.
- Cover targets follow the week's order profile: busiest on Monday and Tuesday, quietest on Sunday. Targets are
  scaled so the shifts needed come to about 97% of what the staff can work, as in a centre that is a little short.
  A missing person costs 1000 points, an extra person 10 points. Costs are ten times the benchmark's usual scale so
  that whole-number fairness weights can sit below the cost of a missing person (see --fairness in the solver).
- Each employee has 1 to 3 days they cannot work and 2 to 4 requests to work or not work a given shift (weight 10
  to 30).
- Labour rules (Ontario Employment Standards Act, hours of work; a model, not legal advice):
  - 11 hours off between shifts: the shifts that cannot follow each other are worked out from the shift times;
  - at most 48 hours a week (MaxWeeklyMinutes);
  - 24 hours off each week, or 48 hours off in every two weeks (WeeklyRest).
  Contract rules on top: at most 6 shifts in a row, at least 2 in a row and 2 days off in a row, at most 2 of the 4
  weekends for full-time staff and 3 for part-time staff.

--without drops one labour rule, for the cost-of-each-rule experiment:

    python data/make_warehouse.py --seed 1 --out data/warehouse.txt
    python data/make_warehouse.py --seed 1 --without weekly_rest --out /tmp/no_weekly_rest.txt
"""

from __future__ import annotations

import argparse
import random
from pathlib import Path

DAYS = 28
SHIFT_MINUTES = 480
SHIFTS = {"D": 7 * 60, "E": 15 * 60, "N": 23 * 60}  # start, minutes after midnight
UNPOPULAR = {"N"}
DAILY_REST = 11 * 60  # minutes off between the end of one shift and the start of the next
FULL_TIME, PART_TIME, NO_NIGHTS = 28, 12, 6
FULL_TIME_SHIFTS = (16, 20)  # least and most shifts in the 4 weeks
PART_TIME_SHIFTS = (8, 10)
# Share of the day's staff on each shift, and the week's order profile (Monday first).
SHIFT_SHARE = {"D": 0.43, "E": 0.36, "N": 0.21}
WEEK_PROFILE = (1.15, 1.12, 1.04, 1.0, 1.02, 0.88, 0.79)
LOAD = 0.97  # shifts needed / shifts the staff can work
RULES = ("daily_rest", "weekly_hours", "weekly_rest")


def cannot_follow(t: str, daily_rest: bool) -> list[str]:
    """Shifts that start less than 11 hours after shift t ends, on the next day."""
    if not daily_rest:
        return []
    end = SHIFTS[t] + SHIFT_MINUTES
    return [u for u, start in SHIFTS.items() if 1440 + start - end < DAILY_REST]


def make_instance(seed: int = 1, without: tuple[str, ...] = ()) -> str:
    unknown = set(without) - set(RULES)
    if unknown:
        raise ValueError(f"unknown rules {sorted(unknown)}; known: {', '.join(RULES)}")
    rng = random.Random(seed)
    lines = [
        f"# Synthetic fulfilment centre, seed {seed}, made by data/make_warehouse.py"
        + (f" without {', '.join(without)}" if without else ""),
        "SECTION_HORIZON",
        str(DAYS),
        "",
        "SECTION_SHIFTS",
        "# ShiftID, Length in mins, Shifts which cannot follow this shift | separated",
    ]
    for t in SHIFTS:
        lines.append(f"{t},{SHIFT_MINUTES},{'|'.join(cannot_follow(t, 'daily_rest' not in without))}")

    lines += [
        "",
        "SECTION_STAFF",
        "# ID, MaxShifts, MaxTotalMinutes, MinTotalMinutes, MaxConsecutiveShifts, "
        "MinConsecutiveShifts, MinConsecutiveDaysOff, MaxWeekends",
    ]
    staff = [f"F{k + 1:02d}" for k in range(FULL_TIME)] + [f"P{k + 1:02d}" for k in range(PART_TIME)]
    capacity = 0
    for k, sid in enumerate(staff):
        full = sid.startswith("F")
        lo, hi = FULL_TIME_SHIFTS if full else PART_TIME_SHIFTS
        capacity += hi
        nights = 0 if full and k < NO_NIGHTS else DAYS
        limits = f"D={DAYS}|E={DAYS}|N={nights}"
        lines.append(f"{sid},{limits},{hi * SHIFT_MINUTES},{lo * SHIFT_MINUTES},6,2,2,{2 if full else 3}")

    lines += ["", "SECTION_DAYS_OFF", "# EmployeeID, DayIndexes (start at zero)"]
    days_off = {}
    for sid in staff:
        days_off[sid] = sorted(rng.sample(range(DAYS), rng.randint(1, 3)))
        lines.append(",".join([sid, *map(str, days_off[sid])]))

    on, off = [], []
    for sid in staff:
        for _ in range(rng.randint(2, 4)):
            d = rng.choice([d for d in range(DAYS) if d not in days_off[sid]])
            t = rng.choice(list(SHIFTS))
            (on if rng.random() < 0.4 else off).append(f"{sid},{d},{t},{10 * rng.randint(1, 3)}")
    lines += ["", "SECTION_SHIFT_ON_REQUESTS", "# EmployeeID, Day, ShiftID, Weight", *on]
    lines += ["", "SECTION_SHIFT_OFF_REQUESTS", "# EmployeeID, Day, ShiftID, Weight", *off]

    # Cover: the day's staff follow the order profile, split across shifts; scaled so the total is LOAD * capacity.
    weights = [WEEK_PROFILE[d % 7] * SHIFT_SHARE[t] for d in range(DAYS) for t in SHIFTS]
    scale = LOAD * capacity / sum(weights)
    lines += ["", "SECTION_COVER", "# Day, ShiftID, Requirement, Weight for under, Weight for over"]
    for d in range(DAYS):
        for t in SHIFTS:
            need = max(1, round(scale * WEEK_PROFILE[d % 7] * SHIFT_SHARE[t]))
            lines.append(f"{d},{t},{need},1000,10")

    lines += ["", "SECTION_SHIFT_TIMES", "# ShiftID, Start (minutes after midnight), Unpopular (1 or 0)"]
    lines += [f"{t},{start},{int(t in UNPOPULAR)}" for t, start in SHIFTS.items()]
    lines += ["", "SECTION_ONTARIO", "# Rule, Value"]
    lines.append(f"MaxWeeklyMinutes,{0 if 'weekly_hours' in without else 48 * 60}")
    lines.append(f"WeeklyRest,{0 if 'weekly_rest' in without else 1}")
    lines.append(f"FullTimeMinutes,{FULL_TIME_SHIFTS[1] * SHIFT_MINUTES}")
    return "\n".join(lines) + "\n"


def main() -> None:
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("--seed", type=int, default=1)
    ap.add_argument("--without", action="append", default=[], choices=RULES, help="drop one labour rule")
    ap.add_argument("--out", type=Path, required=True)
    args = ap.parse_args()
    args.out.write_text(make_instance(args.seed, tuple(args.without)), encoding="utf-8")


if __name__ == "__main__":
    main()

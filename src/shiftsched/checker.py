"""Independent roster checker for the Curtois and Qu (2014) model.

Written apart from the solver model: every result in the repo is scored here, never by the solver's own objective.

Boundary rules follow the benchmark's format guide:
- shift rotation and maximum consecutive shifts: the day before and the day after the horizon are days off;
- minimum consecutive shifts: an unlimited run of shifts lies before and after the horizon, so a run of shifts that
  touches either end of the horizon is never too short;
- minimum consecutive days off: an unlimited run of days off lies before and after the horizon, likewise.

Business case (docs/plan.md section 2.4), only when the instance has the Ontario sections:
- weekly hours: minutes in each Monday-Sunday week, each shift counted on the day it starts;
- weekly rest: in each block of two weeks, 24 hours off inside each week or 48 hours off inside the block (a last
  block of one week needs its 24 hours); time outside the horizon does not count as time off;
- fairness: the spread of unpopular shifts (nights, and any shift on a Saturday or Sunday) scaled to a full-time
  contract, in 0.01 shifts; `fairness` is the weight per unit and is added to the objective.
"""

from __future__ import annotations

from dataclasses import dataclass, field

from shiftsched.instance import Instance
from shiftsched.roster import Roster


@dataclass
class CheckReport:
    on_requests: int = 0
    off_requests: int = 0
    under_cover: int = 0
    over_cover: int = 0
    spread: int = 0  # fairness spread in 0.01 unpopular shifts (business case)
    fairness: int = 0  # fairness weight * spread
    violations: list[str] = field(default_factory=list)

    @property
    def base_cost(self) -> int:
        """The benchmark cost, without the fairness term."""
        return self.on_requests + self.off_requests + self.under_cover + self.over_cover

    @property
    def objective(self) -> int:
        return self.base_cost + self.fairness

    @property
    def feasible(self) -> bool:
        return not self.violations

    def summary(self) -> str:
        status = "feasible" if self.feasible else f"INFEASIBLE ({len(self.violations)} violations)"
        return (
            f"objective {self.objective} [{status}]: on requests {self.on_requests}, off requests "
            f"{self.off_requests}, under cover {self.under_cover}, over cover {self.over_cover}"
            + (f", fairness {self.fairness} (spread {self.spread})" if self.fairness or self.spread else "")
        )


def _runs(flags: list[bool]) -> list[tuple[int, int, bool]]:
    """Maximal runs of equal values as (start, length, value)."""
    out = []
    start = 0
    for d in range(1, len(flags) + 1):
        if d == len(flags) or flags[d] != flags[start]:
            out.append((start, d - start, flags[start]))
            start = d
    return out


def _longest_off(intervals: list[tuple[int, int]], lo: int, hi: int) -> int:
    """Longest stretch inside [lo, hi) that no work interval covers."""
    best, at = 0, lo
    for start, end in sorted(intervals):
        if end <= lo or start >= hi:
            continue
        best = max(best, min(start, hi) - at)
        at = max(at, end)
    return max(best, hi - at)


def _ontario(instance: Instance, sid: str, row: list[str | None], v: list[str]) -> None:
    h = instance.horizon
    weeks = (h + 6) // 7
    limit = instance.max_weekly_minutes
    if limit:
        for w in range(weeks):
            minutes = sum(instance.shifts[x].minutes for x in row[7 * w : 7 * w + 7] if x is not None)
            if minutes > limit:
                v.append(f"{sid}: {minutes} minutes in week {w + 1}, most is {limit}")
    if instance.weekly_rest:
        work = []
        for d, x in enumerate(row):
            if x is not None:
                start = 1440 * d + instance.shifts[x].start
                work.append((start, start + instance.shifts[x].minutes))
        end = 1440 * h
        week = 7 * 1440
        for k in range(0, weeks, 2):
            lo1, hi1 = k * week, min((k + 1) * week, end)
            first = _longest_off(work, lo1, hi1) >= 1440
            if hi1 >= end:
                ok = first
            else:
                hi2 = min(hi1 + week, end)
                ok = (first and _longest_off(work, hi1, hi2) >= 1440) or _longest_off(work, lo1, hi2) >= 2880
            if not ok:
                v.append(f"{sid}: no weekly rest in weeks {k + 1}-{min(k + 2, weeks)}")


def check(instance: Instance, roster: Roster, fairness: int = 0) -> CheckReport:
    rep = CheckReport()
    h = instance.horizon
    v = rep.violations

    for sid, day in roster.clashes:
        v.append(f"{sid} has two shifts on day {day}")

    for s in instance.staff:
        row = roster.assign[s.id]
        if len(row) != h:
            v.append(f"{s.id}: roster has {len(row)} days, horizon is {h}")
            continue
        work = [x is not None for x in row]

        for d in range(h - 1):
            a, b = row[d], row[d + 1]
            if a is not None and b is not None and b in instance.shifts[a].cannot_follow:
                v.append(f"{s.id}: {b} on day {d + 1} cannot follow {a} on day {d}")

        for t in instance.shifts:
            n = sum(1 for x in row if x == t)
            limit = s.max_shifts.get(t, h)
            if n > limit:
                v.append(f"{s.id}: {n} {t} shifts, most is {limit}")

        minutes = sum(instance.shifts[x].minutes for x in row if x is not None)
        if minutes > s.max_minutes:
            v.append(f"{s.id}: {minutes} minutes, most is {s.max_minutes}")
        if minutes < s.min_minutes:
            v.append(f"{s.id}: {minutes} minutes, least is {s.min_minutes}")

        for start, length, on in _runs(work):
            touches_edge = start == 0 or start + length == h
            if on and length > s.max_consecutive_shifts:
                v.append(f"{s.id}: {length} shifts in a row from day {start}, most is {s.max_consecutive_shifts}")
            if on and not touches_edge and length < s.min_consecutive_shifts:
                v.append(f"{s.id}: {length} shifts in a row from day {start}, least is {s.min_consecutive_shifts}")
            if not on and not touches_edge and length < s.min_consecutive_days_off:
                v.append(f"{s.id}: {length} days off in a row from day {start}, least is {s.min_consecutive_days_off}")

        weekends = sum(1 for days in instance.weekends if any(work[d] for d in days))
        if weekends > s.max_weekends:
            v.append(f"{s.id}: {weekends} weekends worked, most is {s.max_weekends}")

        for d in instance.days_off.get(s.id, ()):
            if 0 <= d < h and work[d]:
                v.append(f"{s.id}: works on day {d}, a day off")

        _ontario(instance, s.id, row, v)

    if fairness > 0 and instance.full_time_minutes > 0 and instance.staff:
        weekend_days = {d for days in instance.weekends for d in days}
        scaled = []
        for s in instance.staff:
            row = roster.assign[s.id]
            unpopular = sum(
                1 for d, x in enumerate(row) if x is not None and (instance.shifts[x].unpopular or d in weekend_days)
            )
            scaled.append(instance.fairness_coef(s) * unpopular)
        rep.spread = max(scaled) - min(scaled)
        rep.fairness = fairness * rep.spread

    for r in instance.on_requests:
        if roster.assign[r.staff][r.day] != r.shift:
            rep.on_requests += r.weight
    for r in instance.off_requests:
        if roster.assign[r.staff][r.day] == r.shift:
            rep.off_requests += r.weight

    count: dict[tuple[int, str], int] = {}
    for row in roster.assign.values():
        for d, x in enumerate(row):
            if x is not None:
                count[(d, x)] = count.get((d, x), 0) + 1
    for key, c in instance.cover.items():
        n = count.get(key, 0)
        rep.under_cover += max(0, c.requirement - n) * c.weight_under
        rep.over_cover += max(0, n - c.requirement) * c.weight_over

    return rep

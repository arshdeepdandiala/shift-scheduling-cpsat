"""Independent roster checker for the Curtois and Qu (2014) model.

Written apart from the solver model: every result in the repo is scored here, never by the solver's own objective.

Boundary rules follow the benchmark's format guide:
- shift rotation and maximum consecutive shifts: the day before and the day after the horizon are days off;
- minimum consecutive shifts: an unlimited run of shifts lies before and after the horizon, so a run of shifts that
  touches either end of the horizon is never too short;
- minimum consecutive days off: an unlimited run of days off lies before and after the horizon, likewise.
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
    violations: list[str] = field(default_factory=list)

    @property
    def objective(self) -> int:
        return self.on_requests + self.off_requests + self.under_cover + self.over_cover

    @property
    def feasible(self) -> bool:
        return not self.violations

    def summary(self) -> str:
        status = "feasible" if self.feasible else f"INFEASIBLE ({len(self.violations)} violations)"
        return (
            f"objective {self.objective} [{status}]: on requests {self.on_requests}, off requests "
            f"{self.off_requests}, under cover {self.under_cover}, over cover {self.over_cover}"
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


def check(instance: Instance, roster: Roster) -> CheckReport:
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

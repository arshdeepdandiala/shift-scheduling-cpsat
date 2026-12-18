"""CP-SAT model of the Curtois and Qu (2014) staff rostering problem: the yardstick for the tabu search.

One Boolean x[i, d, t] per employee, day and shift type. The hard rules follow the benchmark's format guide and the
boundary rules in `checker.py`, which scores every roster this model returns; the run fails loudly if the model's
own objective and the checker disagree. CP-SAT is used for proven optima and lower bounds on the small instances and
for the equal-time comparison (docs/plan.md section 3.4).
"""

from __future__ import annotations

import time

from ortools.sat.python import cp_model

from shiftsched.checker import check
from shiftsched.instance import Instance
from shiftsched.result import SolveResult
from shiftsched.roster import Roster

STATUS = {
    cp_model.OPTIMAL: "optimal",
    cp_model.FEASIBLE: "feasible",
    cp_model.INFEASIBLE: "infeasible",
    cp_model.MODEL_INVALID: "invalid",
    cp_model.UNKNOWN: "unknown",
}


class RosterModel:
    """Builds the model. `x[(i, d, t)]` and `work[(i, d)]` are kept so a caller can add rules on top."""

    def __init__(self, instance: Instance, fairness: int = 0):
        self.instance = inst = instance
        self.model = m = cp_model.CpModel()
        h = inst.horizon
        shifts = list(inst.shifts)
        self.x: dict[tuple[str, int, str], cp_model.IntVar] = {}
        self.work: dict[tuple[str, int], cp_model.IntVar] = {}
        objective: list = []

        for s in inst.staff:
            i = s.id
            off = inst.days_off.get(i, frozenset())
            for d in range(h):
                xs = []
                for t in shifts:
                    v = m.new_bool_var(f"x_{i}_{d}_{t}")
                    self.x[(i, d, t)] = v
                    xs.append(v)
                    if d in off:
                        m.add(v == 0)
                w = m.new_bool_var(f"w_{i}_{d}")
                m.add(sum(xs) == w)  # at most one shift a day
                self.work[(i, d)] = w

            # Shift rotation: the day before and after the horizon are days off, so only pairs inside it count.
            for d in range(h - 1):
                for a in shifts:
                    for b in inst.shifts[a].cannot_follow:
                        m.add_bool_or([self.x[(i, d, a)].Not(), self.x[(i, d + 1, b)].Not()])

            for t in shifts:
                limit = s.max_shifts.get(t, h)
                if limit < h:
                    m.add(sum(self.x[(i, d, t)] for d in range(h)) <= limit)

            minutes = sum(inst.shifts[t].minutes * self.x[(i, d, t)] for d in range(h) for t in shifts)
            m.add(minutes <= s.max_minutes)
            m.add(minutes >= s.min_minutes)

            w = [self.work[(i, d)] for d in range(h)]
            cmax = s.max_consecutive_shifts
            for d in range(h - cmax):
                m.add(sum(w[d : d + cmax + 1]) <= cmax)

            # A run of k < min shifts with a day off on both sides inside the horizon is forbidden.
            for k in range(1, s.min_consecutive_shifts):
                for d in range(h - k - 1):
                    m.add_bool_or([w[d], *(w[j].Not() for j in range(d + 1, d + k + 1)), w[d + k + 1]])
            # Likewise a run of k < min days off with a shift on both sides.
            for k in range(1, s.min_consecutive_days_off):
                for d in range(h - k - 1):
                    m.add_bool_or([w[d].Not(), *(w[j] for j in range(d + 1, d + k + 1)), w[d + k + 1].Not()])

            weekend_vars = []
            for days in inst.weekends:
                kw = m.new_bool_var(f"k_{i}_{days[0]}")
                for d in days:
                    m.add_implication(w[d], kw)
                weekend_vars.append(kw)
            if len(weekend_vars) > s.max_weekends:
                m.add(sum(weekend_vars) <= s.max_weekends)

            self._ontario(i)

        for r in inst.on_requests:
            objective.append(r.weight * (1 - self.x[(r.staff, r.day, r.shift)]))
        for r in inst.off_requests:
            objective.append(r.weight * self.x[(r.staff, r.day, r.shift)])

        n_staff = len(inst.staff)
        for (d, t), c in inst.cover.items():
            if not 0 <= d < h:
                continue
            n = sum(self.x[(s.id, d, t)] for s in inst.staff)
            under = m.new_int_var(0, max(c.requirement, 0), f"under_{d}_{t}")
            over = m.new_int_var(0, n_staff, f"over_{d}_{t}")
            m.add(n + under - over == c.requirement)
            # At most one of the two is above zero. The objective sees to that at the optimum, but a roster found
            # before the end could carry both, and then its model objective would differ from the checker's.
            m.add_max_equality(under, [c.requirement - n, 0])
            objective.append(c.weight_under * under + c.weight_over * over)

        if fairness > 0 and inst.full_time_minutes > 0 and inst.staff:
            weekend_days = {d for days in inst.weekends for d in days}
            top = inst.horizon * max(inst.fairness_coef(s) for s in inst.staff)
            scaled = []
            for s in inst.staff:
                v = m.new_int_var(0, top, f"fair_{s.id}")
                m.add(v == inst.fairness_coef(s) * sum(self.unpopular_day(s.id, d, weekend_days) for d in range(h)))
                scaled.append(v)
            # Equalities, not bounds: every roster the solver reports must score the same as in the checker.
            hi = m.new_int_var(0, top, "fair_hi")
            lo = m.new_int_var(0, top, "fair_lo")
            m.add_max_equality(hi, scaled)
            m.add_min_equality(lo, scaled)
            self.fair_scaled, self.fair_hi, self.fair_lo = scaled, hi, lo
            objective.append(fairness * (hi - lo))

        self.objective = sum(objective)
        m.minimize(self.objective)

    def unpopular_day(self, i: str, d: int, weekend_days: set[int]):
        """1 when employee i works a shift on day d that counts as unpopular: any shift on a weekend day, or a shift
        marked unpopular (the night). At most one shift a day, so a plain sum works."""
        if d in weekend_days:
            return self.work[(i, d)]
        return sum(self.x[(i, d, t)] for t, sh in self.instance.shifts.items() if sh.unpopular)

    def _free(self, i: str, g0: int, gap: int) -> cp_model.IntVar:
        """A Boolean that can be true only if employee i works no shift that overlaps [g0, g0 + gap)."""
        inst, m = self.instance, self.model
        f = m.new_bool_var(f"free_{i}_{g0}_{gap}")
        for d in range(max(0, g0 // 1440 - 1), min(inst.horizon, (g0 + gap) // 1440 + 1)):
            for t, sh in inst.shifts.items():
                start = 1440 * d + sh.start
                if start < g0 + gap and start + sh.minutes > g0:
                    m.add_implication(f, self.x[(i, d, t)].Not())
        return f

    def _has_gap(self, i: str, lo: int, hi: int, gap: int):
        """A Boolean that can be true only if employee i has `gap` minutes off inside [lo, hi). If such a stretch
        exists, one starts at lo or where some shift ends, so those starts are the candidates (as in the C++ scorer).
        None when the window is shorter than the gap."""
        inst, m = self.instance, self.model
        starts = {lo}
        for d in range(inst.horizon):
            for sh in inst.shifts.values():
                end = 1440 * d + sh.start + sh.minutes
                if lo <= end <= hi - gap:
                    starts.add(end)
        frees = [self._free(i, g0, gap) for g0 in sorted(starts) if g0 + gap <= hi]
        if not frees:
            return None
        g = m.new_bool_var(f"gap_{i}_{lo}_{gap}")
        m.add_bool_or(frees).only_enforce_if(g)
        return g

    def _ontario(self, i: str) -> None:
        """Weekly hours and weekly rest for employee i (business case only; docs/plan.md section 2.4)."""
        inst, m = self.instance, self.model
        h = inst.horizon
        weeks = (h + 6) // 7
        if inst.max_weekly_minutes:
            for w in range(weeks):
                days = range(7 * w, min(7 * w + 7, h))
                week = sum(sh.minutes * self.x[(i, d, t)] for d in days for t, sh in inst.shifts.items())
                m.add(week <= inst.max_weekly_minutes)
        if not inst.weekly_rest:
            return
        end, week = 1440 * h, 7 * 1440
        for k in range(0, weeks, 2):
            lo1, hi1 = k * week, min((k + 1) * week, end)
            first = self._has_gap(i, lo1, hi1, 1440)
            if hi1 >= end:
                m.add_bool_or([first] if first is not None else [])
                continue
            hi2 = min(hi1 + week, end)
            second = self._has_gap(i, hi1, hi2, 1440)
            either = self._has_gap(i, lo1, hi2, 2880)
            options = [] if either is None else [either]
            if first is not None and second is not None:
                both = m.new_bool_var(f"both_{i}_{k}")
                m.add_implication(both, first)
                m.add_implication(both, second)
                options.append(both)
            m.add_bool_or(options)

    def add_hint(self, roster: Roster) -> None:
        for (i, d, t), v in self.x.items():
            self.model.add_hint(v, roster.assign[i][d] == t)

    def roster(self, solver: cp_model.CpSolver) -> Roster:
        out = Roster.empty(self.instance)
        for (i, d, t), v in self.x.items():
            if solver.boolean_value(v):
                out.assign[i][d] = t
        return out


def solve_cpsat(
    instance: Instance,
    time_limit: float = 120.0,
    workers: int = 4,
    seed: int = 0,
    hint: Roster | None = None,
    log: bool = False,
    fairness: int = 0,
    memory_mb: int = 0,
) -> SolveResult:
    start = time.perf_counter()
    rm = RosterModel(instance, fairness)
    if hint is not None:
        rm.add_hint(hint)
    solver = cp_model.CpSolver()
    solver.parameters.max_time_in_seconds = time_limit
    solver.parameters.num_workers = workers
    solver.parameters.random_seed = seed
    solver.parameters.log_search_progress = log
    if memory_mb > 0:  # CP-SAT stops searching (and keeps its best roster) once it uses this much memory
        solver.parameters.max_memory_in_mb = memory_mb
    code = solver.solve(rm.model)
    seconds = time.perf_counter() - start
    status = STATUS.get(code, str(code))
    if code not in (cp_model.OPTIMAL, cp_model.FEASIBLE):
        return SolveResult("cpsat", None, None, status, None, seconds)
    roster = rm.roster(solver)
    report = check(instance, roster, fairness)
    if report.objective != round(solver.objective_value):
        raise AssertionError(f"model objective {solver.objective_value} but checker scores {report.objective}")
    return SolveResult("cpsat", roster, report, status, solver.best_objective_bound, seconds)

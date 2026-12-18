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
    """Builds the model. `x[(i, d, t)]` and `work[(i, d)]` are kept so a caller can add rules on top (M5)."""

    def __init__(self, instance: Instance):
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
            objective.append(c.weight_under * under + c.weight_over * over)

        self.objective = sum(objective)
        m.minimize(self.objective)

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
    memory_mb: int = 0,
) -> SolveResult:
    start = time.perf_counter()
    rm = RosterModel(instance)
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
    report = check(instance, roster)
    if report.objective != round(solver.objective_value):
        raise AssertionError(f"model objective {solver.objective_value} but checker scores {report.objective}")
    return SolveResult("cpsat", roster, report, status, solver.best_objective_bound, seconds)

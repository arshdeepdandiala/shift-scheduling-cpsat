"""What every method returns: the roster, the checker's report on it, and how the run ended."""

from __future__ import annotations

from dataclasses import dataclass

from shiftsched.checker import CheckReport
from shiftsched.roster import Roster


@dataclass
class SolveResult:
    method: str
    roster: Roster | None
    report: CheckReport | None
    status: str  # optimal, feasible, infeasible, unknown for CP-SAT; done for the baselines
    bound: float | None  # proven lower bound (CP-SAT only)
    seconds: float

    @property
    def objective(self) -> int | None:
        return self.report.objective if self.report else None

    @property
    def feasible(self) -> bool:
        return self.report is not None and self.report.feasible

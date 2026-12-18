"""Shared by the experiment scripts: run one solver job, score its roster with the Python checker, keep one CSV row.

Every number that reaches a results table comes from `shiftsched.checker.check` on the roster file the solver wrote,
never from the solver's own report. The solver's report is kept only to check that the two agree.
"""

from __future__ import annotations

import csv
import os
import re
import subprocess
import tempfile
from concurrent.futures import ThreadPoolExecutor
from dataclasses import dataclass, field
from pathlib import Path

from shiftsched.checker import check
from shiftsched.instance import read_instance
from shiftsched.roster import read_roster_xml

ROOT = Path(__file__).resolve().parents[1]
DATA = ROOT / "data" / "curtois"
BEST = {r["instance"]: r for r in csv.DictReader((ROOT / "data" / "best_known.csv").open())}
LINE = re.compile(r"(\w+)=(\S*)")


@dataclass(frozen=True)
class Job:
    instance: str  # e.g. Instance7
    method: str  # greedy, hill, tabu or cpsat
    seconds: float
    seed: int = 1
    config: str = "default"  # a label for the parameter set
    args: tuple[str, ...] = field(default_factory=tuple)  # extra command-line arguments
    workers: int = 1  # CP-SAT workers


def instance_range(spec: str) -> list[str]:
    """'1-6' or '1,3,7' to instance names."""
    if "-" in spec:
        lo, hi = map(int, spec.split("-"))
        ks = range(lo, hi + 1)
    else:
        ks = [int(x) for x in spec.split(",")]
    return [f"Instance{k}" for k in ks]


def run_job(job: Job, binary: str, data: Path = DATA) -> dict:
    inst_path = data / "instances" / f"{job.instance}.txt"
    with tempfile.TemporaryDirectory() as tmp:
        out = Path(tmp) / "roster.xml"
        if job.method == "cpsat":
            cmd = ["shiftsched", "cpsat", "--instance", str(inst_path), "--time", str(job.seconds)]
            cmd += ["--workers", str(job.workers), "--seed", str(job.seed), "--out", str(out), *job.args]
        else:
            cmd = [binary, "solve", str(inst_path), "--method", job.method, "--time", str(job.seconds)]
            cmd += ["--seed", str(job.seed), "--out", str(out), *job.args]
        proc = subprocess.run(cmd, capture_output=True, text=True, check=False)
        first = proc.stdout.splitlines()[0] if proc.stdout else ""
        report = dict(LINE.findall(first))
        row = {
            "instance": job.instance,
            "method": job.method,
            "config": job.config,
            "seed": job.seed,
            "time_limit": job.seconds,
            "workers": job.workers,
            "objective": "",
            "legal": 0,
            "rule_breaks": "",
            "gap_pct": "",
            "bound": report.get("bound", ""),
            "status": report.get("status", "done" if out.exists() else "error"),
            "seconds": report.get("seconds", ""),
            "scores_match": "",
        }
        if out.exists():
            inst = read_instance(inst_path)
            rep = check(inst, read_roster_xml(out, inst))
            best = int(BEST[job.instance]["best_known"])
            row.update(
                objective=rep.objective,
                legal=int(rep.feasible),
                rule_breaks=len(rep.violations),
                gap_pct=round(100.0 * (rep.objective - best) / best, 2) if rep.feasible else "",
                scores_match=int(
                    str(rep.objective) == report.get("objective") and str(int(rep.feasible)) == report.get("legal")
                ),
            )
        elif proc.returncode not in (0, 1):
            row["status"] = f"error: {(proc.stderr or proc.stdout).strip()[:200]}"
        return row


def run_all(jobs: list[Job], binary: str, parallel: int | None = None, data: Path = DATA) -> list[dict]:
    """Runs jobs side by side, one per core by default (each job is single-threaded unless it is CP-SAT)."""
    parallel = parallel or os.cpu_count() or 1
    with ThreadPoolExecutor(max_workers=parallel) as pool:
        return list(pool.map(lambda j: run_job(j, binary, data), jobs))


def write_csv(rows: list[dict], path: Path) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    with path.open("w", newline="") as f:
        w = csv.DictWriter(f, fieldnames=list(rows[0]))
        w.writeheader()
        w.writerows(rows)

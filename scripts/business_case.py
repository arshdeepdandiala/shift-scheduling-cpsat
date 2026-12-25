"""M5 business case: the synthetic fulfilment centre with the Ontario rules and a fairness term (docs/plan.md 2.4).

Two steps, like M4:

    python scripts/business_case.py run --time 120 --seeds 5 --out runs/m5.csv
    python scripts/business_case.py run --part cpsat ...      (or --part search: the CI workflow runs the two apart)
    python scripts/business_case.py report --runs runs/m5.csv --out results/

`run` makes the instances with data/make_warehouse.py (seed 1, and one copy without each labour rule), runs the
solvers and scores every roster with the Python checker, the same way the M4 scripts do. Tabu search runs with the
ejection chains (N6) on, unless a setting says otherwise. Five experiments:

  plain     greedy, tabu search and CP-SAT on the full rule set, no fairness term
  chains    tabu search with no fairness term and the ejection chains off
  fairness  tabu search at fairness weights 0, 1, 2, 5, 10 and 20; CP-SAT at 1 and 5
  rules     tabu search and CP-SAT with each labour rule taken out, to price the rule. CP-SAT starts from its
            cheapest roster with every rule in, which is legal without the rule too
  parts     tabu search at weight 5 without the chains, without the fairness swaps, and with the fairness guide

`report` writes m5_runs.csv, m5.md (the tables) and fairness.svg (the trade-off chart) into --out.

Units: costs are the instance's points (a missing person 1000, an extra person 10, a request 10 to 30). The fairness
weight is points per 0.01 unpopular shifts of spread, so at weight 10 one shift of spread costs as much as one
missing person. Spread is shown in shifts, on the full-time scale.
"""

from __future__ import annotations

import argparse
import csv
import importlib.util
import os
import re
import shutil
import statistics
import subprocess
import sys
import tempfile
from concurrent.futures import ThreadPoolExecutor
from dataclasses import dataclass
from pathlib import Path

from report import FONT, GRID, SERIES, SURFACE, TEXT_2, nice_ticks, svg, text

from shiftsched.checker import check
from shiftsched.instance import Instance, read_instance
from shiftsched.roster import Roster, read_roster_xml

ROOT = Path(__file__).resolve().parents[1]
LINE = re.compile(r"(\w+)=(\S*)")
FAIRNESS_WEIGHTS = (0, 1, 2, 5, 10, 20)
CPSAT_WEIGHTS = (1, 5)
PARTS_WEIGHT = 5
VARIANTS = ("warehouse", "no_daily_rest", "no_weekly_hours", "no_weekly_rest")
METHOD_LABEL = {"greedy": "greedy", "tabu": "tabu search", "cpsat": "CP-SAT"}
RULE_LABEL = {
    "no_daily_rest": "11 hours off between shifts",
    "no_weekly_hours": "At most 48 hours a week",
    "no_weekly_rest": "Weekly rest (24 h a week or 48 h in two)",
}
# Tabu search settings for the business case. The default has the ejection chains (N6) and the fairness swaps, and
# no fairness guide; the others take one part out or add the guide, for the ablation at weight PARTS_WEIGHT.
PART_CONFIGS = {
    "chains and swaps (default)": ("--chains",),
    "no chains": (),
    "no fairness swaps": ("--chains", "--no-fairness-moves"),
    "fairness guide added": ("--chains", "--fairness-guide"),
}
DEFAULT_CONFIG = "chains and swaps (default)"
DEFAULT_ARGS = PART_CONFIGS[DEFAULT_CONFIG]


@dataclass(frozen=True)
class Job:
    experiment: str
    variant: str
    method: str  # greedy, tabu or cpsat
    mu: int
    seed: int
    seconds: float
    config: str = DEFAULT_CONFIG
    args: tuple[str, ...] = DEFAULT_ARGS
    workers: int = 1
    hint: bool = False  # CP-SAT only: start from the plain CP-SAT roster


def make_instances(folder: Path) -> dict[str, Path]:
    spec = importlib.util.spec_from_file_location("make_warehouse", ROOT / "data" / "make_warehouse.py")
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    paths = {}
    for v in VARIANTS:
        without = () if v == "warehouse" else (v.removeprefix("no_"),)
        paths[v] = folder / f"{v}.txt"
        paths[v].write_text(mod.make_instance(seed=1, without=without))
    committed = (ROOT / "data" / "warehouse.txt").read_text()
    if committed != paths["warehouse"].read_text():
        sys.exit("data/warehouse.txt is out of date: run data/make_warehouse.py --seed 1 --out data/warehouse.txt")
    return paths


def people_missing(inst: Instance, roster: Roster) -> int:
    out = 0
    for (d, t), c in inst.cover.items():
        n = sum(1 for s in inst.staff if roster.assign[s.id][d] == t)
        out += max(0, c.requirement - n)
    return out


def requests_broken(inst: Instance, roster: Roster) -> int:
    on = sum(1 for r in inst.on_requests if roster.assign[r.staff][r.day] != r.shift)
    off = sum(1 for r in inst.off_requests if roster.assign[r.staff][r.day] == r.shift)
    return on + off


def run_job(job: Job, paths: dict[str, Path], binary: str, hint: Path | None = None, keep: Path | None = None) -> dict:
    """Run one job. `hint` is a roster for CP-SAT to start from; `keep` is where to copy the roster it finds."""
    inst_path = paths[job.variant]
    with tempfile.TemporaryDirectory() as tmp:
        out = Path(tmp) / "roster.xml"
        if job.method == "cpsat":
            cmd = ["shiftsched", "cpsat", "--instance", str(inst_path), "--time", str(job.seconds)]
            cmd += ["--workers", str(job.workers), "--seed", str(job.seed), "--fairness", str(job.mu)]
            if hint is not None:
                cmd += ["--hint", str(hint)]
        else:
            cmd = [binary, "solve", str(inst_path), "--method", job.method, "--time", str(job.seconds)]
            cmd += ["--seed", str(job.seed), "--fairness", str(job.mu), *job.args]
        proc = subprocess.run([*cmd, "--out", str(out)], capture_output=True, text=True, check=False)
        report = dict(LINE.findall(proc.stdout.splitlines()[0] if proc.stdout else ""))
        row = {
            "experiment": job.experiment,
            "variant": job.variant,
            "method": job.method,
            "config": job.config,
            "mu": job.mu,
            "seed": job.seed,
            "time_limit": job.seconds,
            "workers": job.workers,
            "hinted": int(hint is not None),
            "objective": "",
            "base_cost": "",
            "legal": 0,
            "rule_breaks": "",
            "people_missing": "",
            "requests_broken": "",
            "spread": "",
            "status": report.get("status", "done" if out.exists() else "error"),
            "bound": report.get("bound", ""),
            "seconds": report.get("seconds", ""),
            "scores_match": "",
        }
        if out.exists():
            if keep is not None:
                shutil.copyfile(out, keep)
            inst = read_instance(inst_path)
            roster = read_roster_xml(out, inst)
            rep = check(inst, roster, job.mu)
            # The spread is reported at every weight, so the weight-0 runs have a place on the trade-off chart.
            spread = check(inst, roster, 1).spread
            row.update(
                objective=rep.objective,
                base_cost=rep.base_cost,
                legal=int(rep.feasible),
                rule_breaks=len(rep.violations),
                people_missing=people_missing(inst, roster),
                requests_broken=requests_broken(inst, roster),
                spread=spread,
                scores_match=int(
                    str(rep.objective) == report.get("objective") and str(int(rep.feasible)) == report.get("legal")
                ),
            )
        elif proc.returncode not in (0, 1) or not report:
            row["status"] = f"error: {(proc.stderr or proc.stdout).strip()[-200:]}"
        return row


def jobs_for(time_limit: float, seeds: int, cpsat_workers: int, cpsat_seeds: int = 1) -> tuple[list[Job], list[Job]]:
    """Single-threaded jobs (greedy, tabu) and CP-SAT jobs, which run one at a time. CP-SAT on the full rule set with
    no fairness term runs `cpsat_seeds` seeds, because its result on this instance swings from run to run."""
    ss = range(1, seeds + 1)
    single = [Job("plain", "warehouse", "greedy", 0, 1, time_limit, "", ())]
    single += [Job("chains", "warehouse", "tabu", 0, s, time_limit, "no chains", ()) for s in ss]
    single += [Job("fairness", "warehouse", "tabu", mu, s, time_limit) for mu in FAIRNESS_WEIGHTS for s in ss]
    single += [Job("rules", v, "tabu", 0, s, time_limit) for v in VARIANTS[1:] for s in ss]
    single += [
        Job("parts", "warehouse", "tabu", PARTS_WEIGHT, s, time_limit, label, extra)
        for label, extra in PART_CONFIGS.items()
        if label != DEFAULT_CONFIG
        for s in ss
    ]
    w = cpsat_workers
    cp = [Job("fairness", "warehouse", "cpsat", 0, s, time_limit, "", workers=w) for s in range(cpsat_seeds)]
    cp += [Job("fairness", "warehouse", "cpsat", mu, 0, time_limit, "", workers=w) for mu in CPSAT_WEIGHTS]
    cp += [Job("rules", v, "cpsat", 0, 0, time_limit, "", workers=w, hint=True) for v in VARIANTS[1:]]
    return single, cp


def cmd_run(args: argparse.Namespace) -> int:
    single, cp = jobs_for(args.time, args.seeds, args.cpsat_workers, args.cpsat_seeds)
    if args.part == "search":
        cp = []
    elif args.part == "cpsat":
        single = []
    with tempfile.TemporaryDirectory() as tmp:
        paths = make_instances(Path(tmp))
        with ThreadPoolExecutor(max_workers=args.parallel or os.cpu_count() or 1) as pool:  # one job per core
            rows = list(pool.map(lambda j: run_job(j, paths, args.roster), single))
        # The fairness CP-SAT jobs run first; the one with the lowest base cost seeds the CP-SAT jobs without a rule.
        best, last = Path(tmp) / "best_cpsat.xml", Path(tmp) / "last_cpsat.xml"
        best_cost = None
        for j in cp:
            keep = last if j.experiment == "fairness" else None
            hint = best if j.hint and best.exists() else None
            row = run_job(j, paths, args.roster, hint, keep)
            rows.append(row)
            if keep is not None and row["legal"] and (best_cost is None or row["base_cost"] < best_cost):
                best_cost = row["base_cost"]
                shutil.copyfile(last, best)
    for r in rows:
        print(
            f"{r['experiment']:9} {r['variant']:16} {r['method']:6} {r['config']:18} mu {r['mu']:>2} seed {r['seed']} "
            f"objective {r['objective']:>6} legal {r['legal']} missing {r['people_missing']:>3} "
            f"spread {r['spread']:>5} {r['status']}"
        )
    args.out.parent.mkdir(parents=True, exist_ok=True)
    with args.out.open("w", newline="") as f:
        w = csv.DictWriter(f, fieldnames=list(rows[0]))
        w.writeheader()
        w.writerows(rows)
    bad = [r for r in rows if r["scores_match"] == 0]
    if bad:
        print(f"{len(bad)} runs where the solver and the checker disagree", file=sys.stderr)
        return 1
    return 0


# ---- report ----


def load(paths: list[Path]) -> list[dict]:
    rows = []
    for p in paths:
        for f in sorted(p.glob("*.csv")) if p.is_dir() else [p]:
            rows += list(csv.DictReader(f.open()))
    for r in rows:
        for k in ("mu", "seed", "legal", "workers"):
            r[k] = int(r[k])
        for k in ("objective", "base_cost", "people_missing", "requests_broken", "spread", "rule_breaks"):
            r[k] = int(r[k]) if r[k] not in ("", None) else None
    return rows


def pick(rows: list[dict], **want) -> list[dict]:
    return [r for r in rows if all(r[k] == v for k, v in want.items())]


def median_run(runs: list[dict]) -> dict | None:
    """The run with the median objective among the legal ones (the lower middle for an even count)."""
    ok = sorted((r for r in runs if r["legal"]), key=lambda r: r["objective"])
    return ok[(len(ok) - 1) // 2] if ok else None


def best_run(runs: list[dict]) -> dict | None:
    ok = [r for r in runs if r["legal"]]
    return min(ok, key=lambda r: r["objective"]) if ok else None


def shifts(spread: int | None) -> str:
    return "" if spread is None else f"{spread / 100:g}"


def legal_note(runs: list[dict]) -> str:
    return f"{sum(r['legal'] for r in runs)}/{len(runs)}"


def plain_table(rows: list[dict]) -> list[str]:
    out = [
        "| Method | Runs legal | Cost | People missing | Requests broken | Unpopular-shift spread |",
        "|---|---|---:|---:|---:|---:|",
    ]
    entries = [
        ("Greedy (one pass)", pick(rows, experiment="plain", method="greedy")),
        ("Tabu search, median of seeds", pick(rows, experiment="fairness", method="tabu", mu=0)),
        ("Tabu search without the chains (N6)", pick(rows, experiment="chains")),
        ("CP-SAT, median of seeds", pick(rows, experiment="fairness", method="cpsat", mu=0)),
    ]
    for label, runs in entries:
        if not runs:
            continue
        r = median_run(runs) if len(runs) > 1 else runs[0]
        if r is None or not r["legal"]:
            r0 = runs[0]
            breaks = "" if r0["rule_breaks"] is None else f", {r0['rule_breaks']} rule breaks"
            out.append(f"| {label} | {legal_note(runs)} | not legal{breaks} | | | |")
            continue
        cost = f"{r['objective']:,}"
        if r["method"] == "cpsat":
            cost += f" ({r['status']}, bound {int(float(r['bound'])):,})" if r["bound"] else f" ({r['status']})"
        out.append(
            f"| {label} | {legal_note(runs)} | {cost} | {r['people_missing']} | {r['requests_broken']} | "
            f"{shifts(r['spread'])} |"
        )
    return out


def fairness_points(rows: list[dict]) -> dict[str, list[tuple[int, dict]]]:
    pts: dict[str, list[tuple[int, dict]]] = {"tabu": [], "cpsat": []}
    for method in pts:
        for mu in sorted({r["mu"] for r in pick(rows, experiment="fairness", method=method)}):
            r = median_run(pick(rows, experiment="fairness", method=method, mu=mu))
            if r is not None:
                pts[method].append((mu, r))
    return pts


def fairness_table(rows: list[dict]) -> list[str]:
    out = [
        "| Fairness weight | Method | Runs legal | Total cost | Base cost | People missing | Requests broken "
        "| Spread (shifts) |",
        "|---:|---|---|---:|---:|---:|---:|---:|",
    ]
    for mu in sorted({r["mu"] for r in pick(rows, experiment="fairness")}):
        for method, label in (("tabu", "Tabu search"), ("cpsat", "CP-SAT")):
            runs = pick(rows, experiment="fairness", method=method, mu=mu)
            if not runs:
                continue
            r = median_run(runs)
            if r is None:
                out.append(f"| {mu} | {label} | {legal_note(runs)} | not legal | | | | |")
                continue
            out.append(
                f"| {mu} | {label} | {legal_note(runs)} | {r['objective']:,} | {r['base_cost']:,} | "
                f"{r['people_missing']} | {r['requests_broken']} | {shifts(r['spread'])} |"
            )
    return out


def bound(r: dict) -> int:
    return round(float(r["bound"]))


def rules_table(rows: list[dict]) -> list[str]:
    """Each rule's price as a range: the best cost with every rule in minus the best without the rule.

    Costs are base costs (no fairness term), so every legal warehouse roster counts, whatever its weight. The best
    roster with every rule in is legal without any one of them, so it counts on both sides. The low ends of the
    ranges are CP-SAT's lower bounds from the runs with no fairness term."""
    ws = [r for r in rows if r["variant"] == "warehouse" and r["method"] != "greedy" and r["legal"]]
    if not ws:
        return ["No legal roster with every rule in."]
    best_with = min(ws, key=lambda r: r["base_cost"])
    hi_with = best_with["base_cost"]
    plain_cp = [r for r in rows if r["variant"] == "warehouse" and r["method"] == "cpsat" and r["mu"] == 0]
    lo_with = max((bound(r) for r in plain_cp if r["bound"]), default=0)
    out = [
        f"Best cost with every rule in: {hi_with:,} ({METHOD_LABEL[best_with['method']]}, "
        f"{best_with['people_missing']} people missing), and CP-SAT proves it is at least {lo_with:,}.",
        "",
        "| Rule taken out | Best cost without it | CP-SAT's lower bound without it | What the rule costs |",
        "|---|---:|---:|---:|",
    ]
    for v in VARIANTS[1:]:
        runs = pick(rows, experiment="rules", variant=v)
        r = best_run(runs)
        hi = hi_with if r is None or r["objective"] >= hi_with else r["objective"]
        who = "the roster with every rule" if hi == hi_with else METHOD_LABEL[r["method"]]
        lo = max((bound(x) for x in runs if x["method"] == "cpsat" and x["bound"]), default=0)
        price_lo, price_hi = max(0, lo_with - hi), max(0, hi_with - lo)
        out.append(f"| {RULE_LABEL[v]} | {hi:,} ({who}) | {lo:,} | {price_lo:,} to {price_hi:,} |")
    return out


def parts_table(rows: list[dict]) -> list[str]:
    out = [
        f"| Tabu search at weight {PARTS_WEIGHT} | Runs legal | Median total cost | Median spread (shifts) "
        "| Median people missing |",
        "|---|---|---:|---:|---:|",
    ]
    for label in PART_CONFIGS:
        if label == DEFAULT_CONFIG:
            runs = pick(rows, experiment="fairness", method="tabu", mu=PARTS_WEIGHT)
        else:
            runs = pick(rows, experiment="parts", config=label)
        ok = [r for r in runs if r["legal"]]
        if not runs:
            continue
        if not ok:
            out.append(f"| {label} | {legal_note(runs)} | not legal | | |")
            continue
        cost, spread, missing = (statistics.median(r[k] for r in ok) for k in ("objective", "spread", "people_missing"))
        out.append(f"| {label} | {legal_note(runs)} | {cost:,.0f} | {spread / 100:g} | {missing:g} |")
    return out


def fairness_svg(rows: list[dict], out: Path) -> None:
    """Base cost against spread, one point per fairness weight (median seed), tabu search and CP-SAT."""
    pts = fairness_points(rows)
    every = [r for series in pts.values() for _, r in series]
    if len(pts["tabu"]) < 2:
        return
    w, h, left, top, right, bottom = 720, 440, 76, 92, 24, 56
    pw, ph = w - left - right, h - top - bottom
    xmax = max(r["spread"] for r in every) / 100 * 1.1
    ymax = max(r["base_cost"] for r in every) * 1.1
    xs = lambda v: left + pw * v / xmax  # noqa: E731
    ys = lambda v: top + ph * (1 - v / ymax)  # noqa: E731
    body = [
        text(left, 24, "What fairer rosters cost", 15, weight="600"),
        text(
            left,
            40,
            "Each point is one fairness weight (tabu search: median of the seeds). Lower and further left is better.",
            12,
            TEXT_2,
        ),
    ]
    lx = left
    for i, label in enumerate(("Tabu search", "CP-SAT, same time")):
        if i == 1 and not pts["cpsat"]:
            continue
        body.append(f'<rect x="{lx}" y="54" width="12" height="12" rx="2" fill="{SERIES[i]}"/>')
        body.append(text(lx + 18, 64, label, 12))
        lx += 34 + 7.2 * len(label)
    for v in nice_ticks(0, ymax):
        body.append(f'<line x1="{left}" x2="{left + pw}" y1="{ys(v):.1f}" y2="{ys(v):.1f}" stroke="{GRID}"/>')
        body.append(text(left - 6, ys(v) + 4, f"{v:,.0f}", 10, TEXT_2, "end"))
    for v in nice_ticks(0, xmax):
        body.append(text(xs(v), top + ph + 16, f"{v:g}", 10, TEXT_2, "middle"))
    body.append(f'<line x1="{left}" x2="{left + pw}" y1="{top + ph}" y2="{top + ph}" stroke="{TEXT_2}"/>')
    body.append(
        text(
            left + pw / 2,
            h - 14,
            "Spread of unpopular shifts between staff (shifts, full-time scale)",
            12,
            TEXT_2,
            "middle",
        )
    )
    body.append(
        f'<text transform="translate(16,{top + ph / 2:.1f}) rotate(-90)" font-size="12" fill="{TEXT_2}" '
        f'text-anchor="middle" style="{FONT}">Cost without the fairness term (points)</text>'
    )
    for idx, method in enumerate(("tabu", "cpsat")):
        series = sorted(pts[method], key=lambda p: p[1]["spread"])
        if len(series) > 1 and method == "tabu":
            line = " ".join(f"{xs(r['spread'] / 100):.1f},{ys(r['base_cost']):.1f}" for _, r in series)
            body.append(f'<polyline points="{line}" fill="none" stroke="{SERIES[idx]}" stroke-width="2"/>')
        for mu, r in series:
            x, y = xs(r["spread"] / 100), ys(r["base_cost"])
            body.append(
                f'<circle cx="{x:.1f}" cy="{y:.1f}" r="5" fill="{SERIES[idx]}" stroke="{SURFACE}" stroke-width="2"/>'
            )
            body.append(text(x + 8, y - 8, f"weight {mu}", 10, TEXT_2))
    out.write_text(svg(w, h, body, "Cost without the fairness term against the fairness spread, by fairness weight"))


def cmd_report(args: argparse.Namespace) -> int:
    rows = load(args.runs)
    args.out.mkdir(parents=True, exist_ok=True)
    with (args.out / "m5_runs.csv").open("w", newline="") as f:
        fields = list(rows[0])
        w = csv.DictWriter(f, fieldnames=fields)
        w.writeheader()
        w.writerows({k: ("" if r[k] is None else r[k]) for k in fields} for r in rows)
    limit = rows[0]["time_limit"]
    seeds = len({r["seed"] for r in rows if r["method"] == "tabu"})
    workers = next((r["workers"] for r in rows if r["method"] == "cpsat"), 0)
    cp_seeds = len(pick(rows, experiment="fairness", method="cpsat", mu=0))
    plural = "" if seeds == 1 else "s"
    lines = [
        "# M5 results: the fulfilment centre",
        "",
        f"{args.source} Every run had {float(limit):g} s. Tabu search ran {seeds} seed{plural} per setting on one "
        "thread each; "
        f"CP-SAT ran with {workers} workers: {cp_seeds} seed{'' if cp_seeds == 1 else 's'} on the full rule set "
        "with no fairness term, once per other setting. "
        "Every roster was scored by the Python checker.",
        "",
        "## Rostering the centre, no fairness term",
        "",
        *plain_table(rows),
        "",
        "## Fairness against cost",
        "",
        "The weight is points per 0.01 unpopular shifts of spread; at 10, one shift of spread costs as much as one "
        "missing person.",
        "",
        *fairness_table(rows),
        "",
        "## What each labour rule costs",
        "",
        "A rule's price is the cheapest roster with it minus the cheapest without it, in base cost (no fairness "
        "term). Neither cheapest roster is proven, so the price is a range: the best rosters found give one end and "
        "CP-SAT's lower bounds the other. The roster with every rule in is legal without any one of them, so it "
        "counts on both sides, and the CP-SAT runs without a rule start from the cheapest CP-SAT roster.",
        "",
        *rules_table(rows),
        "",
        "## The parts of the search",
        "",
        *parts_table(rows),
        "",
    ]
    (args.out / "m5.md").write_text("\n".join(lines))
    fairness_svg(rows, args.out / "fairness.svg")
    print(f"Wrote m5_runs.csv, m5.md and fairness.svg to {args.out}")
    return 0


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    sub = ap.add_subparsers(dest="command", required=True)
    r = sub.add_parser("run", help="run the experiments and write one CSV")
    r.add_argument("--time", type=float, default=120.0)
    r.add_argument("--seeds", type=int, default=5)
    r.add_argument("--cpsat-workers", type=int, default=4)
    r.add_argument("--cpsat-seeds", type=int, default=5, help="CP-SAT seeds on the full rule set, no fairness term")
    r.add_argument("--part", choices=("all", "search", "cpsat"), default="all", help="greedy and tabu, CP-SAT, or both")
    r.add_argument("--parallel", type=int, help="single-threaded jobs at once (default: one per core)")
    r.add_argument("--roster", default=str(ROOT / "build" / "release" / "roster"))
    r.add_argument("--out", type=Path, required=True)
    p = sub.add_parser("report", help="write the tables and the chart")
    p.add_argument("--runs", type=Path, nargs="+", required=True)
    p.add_argument("--out", type=Path, required=True)
    p.add_argument("--source", default="Local run.", help="one sentence on where the runs came from")
    args = ap.parse_args()
    return cmd_run(args) if args.command == "run" else cmd_report(args)


if __name__ == "__main__":
    raise SystemExit(main())

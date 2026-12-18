"""Turn the M4 experiment CSVs into result tables and two charts.

Reads every CSV in --runs, named by experiment: main_*.csv (tabu, hill climbing, greedy at the main time limit),
cpsat1_*.csv and cpsat4_*.csv (CP-SAT with 1 and 4 workers), curve_*.csv (the time curve) and ablation_*.csv.
Writes, into --out:

  m4_runs.csv     every run in one file, with an `experiment` column
  m4.md           the result tables
  time_curve.svg  gap against time on the time-curve instances, tabu search and CP-SAT
  ablation.svg    mean gap with each part of the search switched off

The charts are plain SVG written with the standard library, like the vehicle routing repo's.

    python scripts/report.py --runs runs/ --out results/

--runs takes several sources, so a later run can be added to the committed results:

    python scripts/report.py --runs results/m4_runs.csv runs/ --out results/
"""

from __future__ import annotations

import argparse
import csv
import statistics
from collections import defaultdict
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
BEST = {r["instance"]: int(r["best_known"]) for r in csv.DictReader((ROOT / "data" / "best_known.csv").open())}
EXPERIMENTS = ("main", "cpsat1", "cpsat4", "curve", "ablation")

# Reference palette on a light surface, as in the vehicle routing repo; text never takes a series colour.
SURFACE, TEXT, TEXT_2, GRID = "#ffffff", "#191919", "#666666", "#e3e3e3"
SERIES = ["#257de0", "#f47230"]
BAND = "#257de0"
FONT = "font-family:system-ui,-apple-system,Segoe UI,Helvetica,Arial,sans-serif"


def num(name: str) -> int:
    return int(name.removeprefix("Instance"))


def load(runs: Path) -> list[dict]:
    """Rows from a directory of experiment CSVs, or from an m4_runs.csv written earlier (to rebuild the tables)."""
    if runs.is_file():
        with runs.open() as f:
            return list(csv.DictReader(f))
    rows = []
    for path in sorted(runs.glob("*.csv")):
        experiment = path.stem.split("_")[0]
        if experiment not in EXPERIMENTS:
            continue
        with path.open() as f:
            for r in csv.DictReader(f):
                r["experiment"] = experiment
                rows.append(r)
    return rows


def legal(r: dict) -> bool:
    return r["legal"] == "1" and r["objective"] != ""


def gap(r: dict) -> float:
    return 100.0 * (int(r["objective"]) - BEST[r["instance"]]) / BEST[r["instance"]]


def cell(r: dict | None) -> str:
    """'objective (gap)' for a legal roster, else why there is none."""
    if r is None:
        return "not run"
    if r["objective"] == "":
        return "no roster"
    if not legal(r):
        return "illegal"
    mark = " *" if r.get("status") == "optimal" else ""
    return f"{int(r['objective'])} ({gap(r):.1f}%){mark}"


def better(a: dict | None, b: dict | None) -> int:
    """1 if run a beats run b, 0 for a tie, -1 if b wins. No legal roster loses to any legal one."""
    va = int(a["objective"]) if a and legal(a) else None
    vb = int(b["objective"]) if b and legal(b) else None
    if va is None and vb is None:
        return 0
    if vb is None:
        return 1
    if va is None:
        return -1
    return (va < vb) - (va > vb)


def median_run(runs: list[dict]) -> dict | None:
    """The median run by objective, counting a run with no legal roster as the worst."""
    if not runs:
        return None
    ranked = sorted(runs, key=rank)
    return ranked[(len(ranked) - 1) // 2]


def rank(r: dict) -> tuple[bool, int]:
    return (not legal(r), int(r["objective"]) if legal(r) else 0)


def best_run(runs: list[dict]) -> dict | None:
    return min(runs, key=rank) if runs else None


def main_tables(rows: list[dict], main_time: float) -> list[str]:
    by = defaultdict(list)
    for r in rows:
        if r["experiment"] in ("main", "cpsat1", "cpsat4") and float(r["time_limit"]) == main_time:
            key = r["method"] if r["method"] != "cpsat" else f"cpsat{r['workers']}"
            by[(r["instance"], key)].append(r)
    for runs in by.values():
        runs.sort(key=lambda r: int(r["seed"]))
    instances = sorted({i for i, _ in by}, key=num)
    seeds = max((len(by[(i, "tabu")]) for i in instances), default=0)
    out = [
        f"## Main run ({main_time:g} s per run)",
        "",
        f"Tabu search runs {seeds} seeds per instance. Each cell is the objective with the gap to the best known value"
        ' in brackets; * marks a proven optimum. "Illegal" means at least one hard rule is broken, "no roster" that'
        " the method returned none in time.",
        "",
        "| Instance | Best known | Tabu best | Tabu median | Legal tabu runs | Hill climbing | Greedy | CP-SAT 1 worker"
        " | CP-SAT 4 workers |",
        "|---|---:|---:|---:|---:|---:|---:|---:|---:|",
    ]
    med_gaps, legal_runs, total_runs = [], 0, 0
    beat_hill = [0, 0]
    one_core, four_core = [0, 0, 0], [0, 0, 0]  # tabu wins, ties, losses
    for i in instances:
        tabu = by[(i, "tabu")]
        med, top = median_run(tabu), best_run(tabu)
        hill = (by.get((i, "hill")) or [None])[0]
        greedy = (by.get((i, "greedy")) or [None])[0]
        cp1 = (by.get((i, "cpsat1")) or [None])[0]
        cp4 = (by.get((i, "cpsat4")) or [None])[0]
        n_legal = sum(legal(r) for r in tabu)
        legal_runs += n_legal
        total_runs += len(tabu)
        if med and legal(med) and num(i) <= 12:
            med_gaps.append(gap(med))
        if hill and legal(hill):
            beat_hill[1] += 1
            beat_hill[0] += better(med, hill) > 0
        if cp1 and tabu:
            one_core[1 - better(tabu[0], cp1)] += 1
        if cp4 and tabu:
            four_core[1 - better(best_run(tabu[:4]), cp4)] += 1
        out.append(
            f"| {num(i)} | {BEST[i]} | {cell(top)} | {cell(med)} | {n_legal}/{len(tabu)} | {cell(hill)}"
            f" | {cell(greedy)} | {cell(cp1)} | {cell(cp4)} |"
        )
    out += [
        "",
        f"- **Legal rosters:** {legal_runs} of {total_runs} tabu runs.",
        "- **Mean gap on instances 1-12 (median run):** "
        + (f"{statistics.fmean(med_gaps):.1f}%." if med_gaps else "no legal median run."),
        f"- **Against hill climbing:** the median tabu run is better on {beat_hill[0]} of the {beat_hill[1]} instances"
        " where hill climbing finds a legal roster.",
        f"- **Against CP-SAT on one core** (tabu seed 1 against CP-SAT with 1 worker): tabu better on {one_core[0]},"
        f" tied on {one_core[1]}, worse on {one_core[2]}.",
        f"- **Against CP-SAT on four cores** (best of tabu seeds 1-4, run side by side, against CP-SAT with 4"
        f" workers): tabu better on {four_core[0]}, tied on {four_core[1]}, worse on {four_core[2]}.",
        "",
    ]
    return out


def curve_data(rows: list[dict]) -> dict:
    """{instance: {method: {time: [runs]}}} from the time-curve runs and the main runs at the same instances."""
    curve_inst = {r["instance"] for r in rows if r["experiment"] == "curve"}
    data: dict = defaultdict(lambda: defaultdict(lambda: defaultdict(list)))
    for r in rows:
        if r["instance"] not in curve_inst:
            continue
        if r["experiment"] in ("curve", "main") and r["method"] == "tabu":
            data[r["instance"]]["tabu"][float(r["time_limit"])].append(r)
        if r["experiment"] in ("curve", "cpsat4") and r["method"] == "cpsat" and r["workers"] == "4":
            data[r["instance"]]["cpsat4"][float(r["time_limit"])].append(r)
    return data


def cpsat_on_curve(data: dict) -> bool:
    """True if CP-SAT found a legal roster at any time limit on any time-curve instance."""
    return any(legal(r) for d in data.values() for runs in d["cpsat4"].values() for r in runs)


def curve_table(data: dict, note: str = "") -> list[str]:
    if not data:
        return []
    times = sorted({t for d in data.values() for t in d["tabu"]})
    with_cp = cpsat_on_curve(data)
    out = [
        "## Time curve",
        "",
        "Gap to the best known value as the time limit grows. Tabu search is the median of its seeds (range in"
        " brackets)"
        + (
            "; CP-SAT runs with 4 workers."
            if with_cp
            else ". CP-SAT returned no roster on these instances, so it is left out."
        ),
        "",
        "| Instance | Method | " + " | ".join(f"{t:g} s" for t in times) + " |",
        "|---|---|" + "---:|" * len(times),
    ]
    for i in sorted(data, key=num):
        methods = (("tabu", "Tabu search"), ("cpsat4", "CP-SAT 4 workers")) if with_cp else (("tabu", "Tabu search"),)
        for method, label in methods:
            cells = []
            for t in times:
                runs = data[i][method].get(t, [])
                gaps = sorted(gap(r) for r in runs if legal(r))
                if not runs:
                    cells.append("no result")
                elif not gaps:
                    cells.append("no legal roster")
                elif len(runs) == 1:
                    cells.append(f"{gaps[0]:.1f}%")
                else:
                    med = median_run(runs)
                    m = f"{gap(med):.1f}%" if legal(med) else "illegal"
                    extra = f", {len(runs) - len(gaps)} illegal" if len(gaps) < len(runs) else ""
                    cells.append(f"{m} ({gaps[0]:.1f}-{gaps[-1]:.1f}%{extra})")
            out.append(f"| {num(i)} | {label} | " + " | ".join(cells) + " |")
    return out + ([""] + [note] if note else []) + [""]


# The order of scripts/ablation.py, so the table reads the same when it is rebuilt from the sorted m4_runs.csv.
ABLATION_ORDER = (
    "full search",
    "no tabu memory",
    "no block swaps (N3)",
    "no cover moves (N4)",
    "no re-planning (N5)",
    "fixed penalties",
    "no restarts",
)


def ablation_summary(rows: list[dict]) -> list[tuple[str, float | None, int, int]]:
    """[(part, mean gap of legal runs, illegal runs, runs)], the full search first, in the order the parts were run."""
    order, acc = [], defaultdict(list)
    for r in rows:
        if r["experiment"] != "ablation":
            continue
        if r["config"] not in acc:
            order.append(r["config"])
        acc[r["config"]].append(r)
    known = [p for p in ABLATION_ORDER if p in acc]
    out = []
    for part in known + [p for p in order if p not in known]:
        runs = acc[part]
        gaps = [gap(r) for r in runs if legal(r)]
        out.append((part, statistics.fmean(gaps) if gaps else None, len(runs) - len(gaps), len(runs)))
    return out


def ablation_table(summary: list, instances: str) -> list[str]:
    if not summary:
        return []
    base = summary[0][1]
    out = [
        f"## Ablation (instances {instances})",
        "",
        "Each row switches off one part of the search and keeps the rest. The mean gap is over the legal runs only, so"
        " a row with illegal runs is better than it looks.",
        "",
        "| Search | Mean gap | Change against the full search | Runs without a legal roster |",
        "|---|---:|---:|---:|",
    ]
    for part, g, bad, n in summary:
        change = "" if g is None or base is None or part == summary[0][0] else f"{g - base:+.1f} points"
        out.append(f"| {part} | {'' if g is None else f'{g:.1f}%'} | {change} | {bad} of {n} |")
    return out + [""]


# ---- charts ----


def text(x, y, s, size=12, color=TEXT, anchor="start", weight="normal"):
    return (
        f'<text x="{x:.1f}" y="{y:.1f}" font-size="{size}" fill="{color}" text-anchor="{anchor}" '
        f'font-weight="{weight}" style="{FONT}">{s}</text>'
    )


def nice_ticks(lo: float, hi: float, count: int = 4) -> list[float]:
    span = max(hi - lo, 1e-9)
    raw = span / count
    mag = 10 ** (len(str(int(raw))) - 1) if raw >= 1 else 0.1
    step = min((m * mag for m in (1, 2, 2.5, 5, 10) if m * mag >= raw), default=raw)
    t = (lo // step) * step
    ticks = []
    while t <= hi + 1e-9:
        if t >= lo - 1e-9:
            ticks.append(round(t, 6))
        t += step
    return ticks


def svg(width: int, height: int, body: list[str], title: str) -> str:
    return (
        f'<svg xmlns="http://www.w3.org/2000/svg" width="{width}" height="{height}" viewBox="0 0 {width} {height}" '
        f'role="img" aria-label="{title}">\n<rect width="100%" height="100%" fill="{SURFACE}"/>\n'
        + "\n".join(body)
        + "\n</svg>\n"
    )


def time_curve_svg(data: dict, out: Path) -> None:
    insts = sorted(data, key=num)
    times = sorted({t for d in data.values() for t in d["tabu"]})
    if not insts or len(times) < 2:
        return
    with_cp = cpsat_on_curve(data)
    labels = ("Tabu search", "CP-SAT, 4 workers") if with_cp else ("Tabu search",)
    subtitle = "Tabu search: median of the seeds, band from best to worst" + (
        ". CP-SAT: 4 workers. Lower is better." if with_cp else ". Lower is better. CP-SAT found no roster here."
    )
    panel_w, gap_w, left, top, h = 230, 36, 56, 92, 380
    w = left + len(insts) * panel_w + (len(insts) - 1) * gap_w + 24
    ph = h - top - 48
    body = [
        text(left, 24, "Gap to the best known value as the time limit grows", 15, weight="600"),
        text(left, 40, subtitle, 12, TEXT_2),
    ]
    lx = left
    for i, label in enumerate(labels):
        body.append(f'<rect x="{lx}" y="54" width="12" height="12" rx="2" fill="{SERIES[i]}"/>')
        body.append(text(lx + 18, 64, label, 12))
        lx += 34 + 7.2 * len(label)
    for k, inst in enumerate(insts):
        x0 = left + k * (panel_w + gap_w)
        xs = {t: x0 + panel_w * j / (len(times) - 1) for j, t in enumerate(times)}
        tabu = {t: [gap(r) for r in data[inst]["tabu"].get(t, []) if legal(r)] for t in times}
        cp = {t: [gap(r) for r in data[inst]["cpsat4"].get(t, []) if legal(r)] for t in times}
        values = [v for d in (tabu, cp) for vs in d.values() for v in vs]
        hi = max(values + [1.0]) * 1.1
        ys = lambda v, hi=hi: top + ph * (1 - v / hi)  # noqa: E731
        for v in nice_ticks(0, hi) if values else []:
            body.append(
                f'<line x1="{x0}" x2="{x0 + panel_w}" y1="{ys(v):.1f}" y2="{ys(v):.1f}" stroke="{GRID}" '
                'stroke-width="1"/>'
            )
            body.append(text(x0 - 6, ys(v) + 4, f"{v:g}%", 10, TEXT_2, "end"))
        body.append(
            f'<line x1="{x0}" x2="{x0 + panel_w}" y1="{top + ph}" y2="{top + ph}" stroke="{TEXT_2}" stroke-width="1"/>'
        )
        for t in times:
            body.append(text(xs[t], top + ph + 16, f"{t:g} s", 10, TEXT_2, "middle"))
        if not any(tabu.values()):
            body.append(text(x0 + panel_w / 2, top + ph / 2, "No legal roster", 12, TEXT_2, "middle"))
            body.append(text(x0 + panel_w / 2, top + ph / 2 + 16, "at any time limit", 12, TEXT_2, "middle"))
        late = [t for t in times if data[inst]["tabu"].get(t) and not tabu[t]]
        if late and any(tabu.values()):
            note = "Tabu: no legal roster at " + ", ".join(f"{t:g} s" for t in late)
            body.append(text(x0 + panel_w / 2, top + ph + 32, note, 10, TEXT_2, "middle"))
        body.append(text(x0 + panel_w / 2, top - 10, f"Instance {num(inst)}", 12, TEXT, "middle", "600"))
        band = [(t, min(v), max(v)) for t, v in tabu.items() if v]
        if len(band) > 1:
            pts = [f"{xs[t]:.1f},{ys(hi_):.1f}" for t, _, hi_ in band] + [
                f"{xs[t]:.1f},{ys(lo):.1f}" for t, lo, _ in reversed(band)
            ]
            body.append(f'<polygon points="{" ".join(pts)}" fill="{BAND}" fill-opacity="0.15" stroke="none"/>')
        for idx, series in enumerate((tabu, cp) if with_cp else (tabu,)):
            pts = [(t, statistics.median(v)) for t, v in series.items() if v]
            if len(pts) > 1:
                line = " ".join(f"{xs[t]:.1f},{ys(v):.1f}" for t, v in pts)
                body.append(
                    f'<polyline points="{line}" fill="none" stroke="{SERIES[idx]}" stroke-width="2" '
                    'stroke-linejoin="round"/>'
                )
            for t, v in pts:
                body.append(
                    f'<circle cx="{xs[t]:.1f}" cy="{ys(v):.1f}" r="4" fill="{SERIES[idx]}" stroke="{SURFACE}" '
                    'stroke-width="2"/>'
                )
        missing = [t for t in times if data[inst]["cpsat4"].get(t) and not cp[t]]
        if missing and with_cp:
            body.append(
                text(
                    x0 + panel_w / 2,
                    top + ph + 32,
                    "CP-SAT: no legal roster at " + ", ".join(f"{t:g} s" for t in missing),
                    10,
                    TEXT_2,
                    "middle",
                )
            )
    out.write_text(svg(w, h + 8, body, "Gap to the best known value against the time limit, tabu search and CP-SAT"))


def ablation_svg(summary: list, instances: str, out: Path) -> None:
    rows = [(p, g, bad) for p, g, bad, _ in summary if g is not None]
    if not rows:
        return
    w, left, right, top, row_h = 720, 190, 150, 64, 30
    h = top + row_h * len(rows) + 40
    pw = w - left - right
    hi = max(g for _, g, _ in rows) * 1.1
    xs = lambda v: left + pw * v / hi  # noqa: E731
    body = [
        text(16, 24, f"What each part of the tabu search is worth (instances {instances})", 15, weight="600"),
        text(16, 40, "Mean gap to the best known value with one part switched off; lower is better", 12, TEXT_2),
    ]
    for v in nice_ticks(0, hi):
        body.append(
            f'<line x1="{xs(v):.1f}" x2="{xs(v):.1f}" y1="{top - 6}" y2="{top + row_h * len(rows)}" stroke="{GRID}" '
            'stroke-width="1"/>'
        )
        body.append(text(xs(v), top + row_h * len(rows) + 16, f"{v:g}%", 10, TEXT_2, "middle"))
    for k, (part, g, bad) in enumerate(rows):
        y = top + k * row_h
        bar_h = row_h - 10
        x1 = xs(g)
        r = min(4.0, (x1 - left) / 2, bar_h / 2)
        body.append(
            f'<path d="M{left},{y:.1f} H{x1 - r:.1f} Q{x1:.1f},{y:.1f} {x1:.1f},{y + r:.1f} V{y + bar_h - r:.1f} '
            f'Q{x1:.1f},{y + bar_h:.1f} {x1 - r:.1f},{y + bar_h:.1f} H{left} Z" fill="{SERIES[0]}"/>'
        )
        body.append(text(left - 8, y + bar_h / 2 + 4, part, 12, TEXT, "end", "600" if k == 0 else "normal"))
        note = f"{g:.1f}%" + (f", {bad} runs illegal" if bad else "")
        body.append(text(x1 + 6, y + bar_h / 2 + 4, note, 11, TEXT))
    body.append(
        f'<line x1="{left}" x2="{left}" y1="{top - 6}" y2="{top + row_h * len(rows)}" stroke="{TEXT_2}" '
        'stroke-width="1"/>'
    )
    out.write_text(svg(w, h, body, "Mean gap with each part of the tabu search switched off"))


def main() -> None:
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument(
        "--runs", type=Path, nargs="+", required=True, help="directories of experiment CSVs, or an m4_runs.csv"
    )
    ap.add_argument("--out", type=Path, default=ROOT / "results")
    ap.add_argument("--main-time", type=float, default=120.0)
    ap.add_argument("--ablation-instances", default="7-15")
    ap.add_argument("--source", default="", help="where the runs came from, for the header of m4.md")
    ap.add_argument("--curve-note", default="", help="a sentence under the time-curve table")
    args = ap.parse_args()

    rows = [r for runs in args.runs for r in load(runs)]
    args.out.mkdir(parents=True, exist_ok=True)
    fields = ["experiment"] + [k for k in rows[0] if k != "experiment"]
    with (args.out / "m4_runs.csv").open("w", newline="") as f:
        w = csv.DictWriter(f, fieldnames=fields)
        w.writeheader()
        w.writerows(
            sorted(
                rows,
                key=lambda r: (
                    r["experiment"],
                    num(r["instance"]),
                    r["method"],
                    r["config"],
                    float(r["time_limit"]),
                    int(r["seed"]),
                ),
            )
        )

    curve = curve_data(rows)
    summary = ablation_summary(rows)
    lines = ["# M4 results: tabu search on all 24 instances", ""]
    if args.source:
        lines += [args.source, ""]
    lines += [
        "Every roster was scored again by the Python checker; the solver's own score is kept only to check that the two"
        " agree. Gaps are against `data/best_known.csv`. All runs are in `m4_runs.csv`.",
        "",
    ]
    lines += main_tables(rows, args.main_time)
    lines += curve_table(curve, args.curve_note)
    lines += ablation_table(summary, args.ablation_instances)
    (args.out / "m4.md").write_text("\n".join(lines).rstrip() + "\n")
    time_curve_svg(curve, args.out / "time_curve.svg")
    ablation_svg(summary, args.ablation_instances, args.out / "ablation.svg")
    print(f"Wrote m4_runs.csv, m4.md, time_curve.svg and ablation.svg to {args.out}")


if __name__ == "__main__":
    main()

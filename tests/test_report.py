"""The ranking rules behind the M4 tables: no legal roster loses to any legal one, ties count as ties."""

import importlib.util
from pathlib import Path

spec = importlib.util.spec_from_file_location("report", Path(__file__).resolve().parents[1] / "scripts" / "report.py")
report = importlib.util.module_from_spec(spec)
spec.loader.exec_module(report)


def run(objective, legal=True, instance="Instance1"):
    value = "" if objective is None else str(objective)
    return {"instance": instance, "objective": value, "legal": "1" if legal else "0"}


def test_a_legal_roster_beats_an_illegal_one_whatever_the_score():
    assert report.better(run(900), run(700, legal=False)) == 1
    assert report.better(run(None), run(900)) == -1
    assert report.better(run(None), run(800, legal=False)) == 0


def test_lower_objective_wins_and_equal_is_a_tie():
    assert report.better(run(607), run(610)) == 1
    assert report.better(run(610), run(607)) == -1
    assert report.better(run(607), run(607)) == 0


def test_median_and_best_put_illegal_runs_last():
    runs = [run(700), run(650), run(None), run(800, legal=False), run(600)]
    assert report.best_run(runs)["objective"] == "600"
    assert report.median_run(runs)["objective"] == "700"


def test_gap_is_against_the_best_known_value():
    assert report.gap(run(607)) == 0.0
    assert round(report.gap(run(667)), 1) == 9.9


def test_ablation_keeps_the_full_search_first_when_rows_come_sorted():
    rows = [dict(run(650), experiment="ablation", config=c) for c in ("fixed penalties", "no restarts", "full search")]
    rows.append(dict(run(700), experiment="main", config="tabu"))
    assert [part for part, *_ in report.ablation_summary(rows)] == ["full search", "fixed penalties", "no restarts"]

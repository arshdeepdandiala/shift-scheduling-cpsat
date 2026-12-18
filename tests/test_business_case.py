"""The business-case rules (weekly hours, weekly rest, fairness) worked out by hand on tests/data/ontario.txt, and
the generator and the CP-SAT model checked against the checker."""

import dataclasses
import importlib.util
from pathlib import Path

import pytest

from shiftsched.checker import check
from shiftsched.instance import read_instance
from shiftsched.roster import Roster

HERE = Path(__file__).parent
ROOT = HERE.parent
OFF = "- " * 14


@pytest.fixture
def ontario():
    return read_instance(HERE / "data" / "ontario.txt")


def roster(a: str, b: str = OFF) -> Roster:
    return Roster({sid: [None if x == "-" else x for x in row.split()] for sid, row in (("A", a), ("B", b))})


def weekly(rep) -> list[str]:
    return [v for v in rep.violations if "week" in v]


def test_reads_the_business_case_sections(ontario):
    assert ontario.shifts["D"].start == 420 and not ontario.shifts["D"].unpopular
    assert ontario.shifts["N"].start == 1380 and ontario.shifts["N"].unpopular
    assert (ontario.max_weekly_minutes, ontario.weekly_rest, ontario.full_time_minutes) == (2400, True, 4800)
    a, b = ontario.staff
    assert (ontario.fairness_coef(a), ontario.fairness_coef(b)) == (100, 200)


def test_five_shifts_a_week_with_a_day_off_each_week_is_legal(ontario):
    assert weekly(check(ontario, roster("D D D D D - - D D D D D - -"))) == []


def test_six_shifts_in_a_week_breaks_the_weekly_hours(ontario):
    rep = check(ontario, roster("D D D D D D - D D D D D - -"))
    assert "A: 2880 minutes in week 1, most is 2400" in rep.violations
    assert not rep.feasible


@pytest.mark.parametrize(
    "row,legal",
    [
        # Day 3 off: 40 hours off in week 1, none of 24 in week 2, and no 48 in the two weeks.
        ("D D D - D D D D D D D D D D", False),
        # Days 3 and 4 off: 64 hours off, which covers the two weeks on its own.
        ("D D D - - D D D D D D D D D", True),
        # A day off in each week: 24 hours or more in each.
        ("D D D - D D D D D D - D D D", True),
        # A night on Sunday ends at 07:00 on Monday, so the stretch off in week 2 starts then: day 7 off gives
        # 07:00 Monday to 07:00 Tuesday, exactly 24 hours.
        ("D D D - D D N - D D D D D D", True),
    ],
)
def test_weekly_rest(ontario, row, legal):
    rep = check(dataclasses.replace(ontario, max_weekly_minutes=0), roster(row))
    broken = [v for v in rep.violations if "weekly rest" in v]
    assert (broken == []) == legal, rep.violations


def test_fairness_spread_scales_part_time_staff_to_full_time(ontario):
    # A works two nights (2 unpopular); B works one night and one Saturday day shift (2 unpopular, coefficient 200).
    r = roster("N - - - N - - - - - - - - -", "N - - - - D - - - - - - - -")
    rep = check(ontario, r, fairness=3)
    assert rep.spread == 2 * 200 - 2 * 100
    assert rep.fairness == 3 * rep.spread
    assert rep.objective == rep.base_cost + rep.fairness
    assert check(ontario, r).fairness == 0  # no weight, no fairness term


def load_generator():
    spec = importlib.util.spec_from_file_location("make_warehouse", ROOT / "data" / "make_warehouse.py")
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


def test_generator_is_seeded_and_matches_the_committed_instance():
    gen = load_generator()
    assert gen.make_instance(seed=1) == gen.make_instance(seed=1)
    assert gen.make_instance(seed=1) != gen.make_instance(seed=2)
    assert gen.make_instance(seed=1) == (ROOT / "data" / "warehouse.txt").read_text()


def test_generator_drops_one_rule_at_a_time(tmp_path):
    gen = load_generator()
    for rule, check_off in [
        ("weekly_hours", lambda i: i.max_weekly_minutes == 0 and i.weekly_rest),
        ("weekly_rest", lambda i: i.max_weekly_minutes == 2880 and not i.weekly_rest),
        ("daily_rest", lambda i: all(not s.cannot_follow for s in i.shifts.values())),
    ]:
        path = tmp_path / f"{rule}.txt"
        path.write_text(gen.make_instance(seed=1, without=(rule,)))
        assert check_off(read_instance(path)), rule


def test_cpsat_keeps_the_weekly_rules_and_matches_the_checker(ontario):
    pytest.importorskip("ortools")
    from shiftsched.cpsat import solve_cpsat

    # Cover every day shift with one person: A and B together must work 14 day shifts in 2 weeks, inside
    # 5 shifts a week each and with the weekly rest.
    inst = dataclasses.replace(ontario, cover={(d, "D"): ontario.cover[(0, "D")] for d in range(14)})
    res = solve_cpsat(inst, time_limit=20, workers=1, fairness=1)
    assert res.feasible and res.status == "optimal"
    assert weekly(res.report) == []
    assert res.report.objective == check(inst, res.roster, 1).objective


def test_cpsat_cli_starts_from_a_hint_and_never_does_worse(ontario, tmp_path, capsys):
    pytest.importorskip("ortools")
    from shiftsched.cli import main
    from shiftsched.roster import write_roster_xml

    hint = roster("D D D D D - - D D D D D - -")
    assert check(ontario, hint, 1).feasible
    write_roster_xml(hint, tmp_path / "hint.xml", ontario.name)
    args = ["cpsat", "--instance", str(HERE / "data" / "ontario.txt"), "--time", "5", "--workers", "1"]
    rc = main([*args, "--fairness", "1", "--hint", str(tmp_path / "hint.xml"), "--out", str(tmp_path / "out.xml")])
    assert rc == 0
    first = capsys.readouterr().out.splitlines()[0]
    objective = int(first.split("objective=")[1].split()[0])
    assert objective <= check(ontario, hint, 1).objective

"""Each hard rule broken on its own, and the objective worked out by hand, on the 7-day mini instance."""

import dataclasses

import pytest

from shiftsched.checker import check
from shiftsched.roster import Roster, read_roster_xml

# A feasible roster. "-" is a day off.
BASE = {
    "A": "E E E - - - -",
    "B": "L L - - E E -",
    "C": "- - - E - - -",
}


def roster(rows: dict[str, str]) -> Roster:
    return Roster({sid: [None if x == "-" else x for x in row.split()] for sid, row in rows.items()})


def with_row(staff: str, row: str) -> Roster:
    return roster({**BASE, staff: row})


def test_base_roster_is_feasible_and_scored_by_hand(mini):
    rep = check(mini, roster(BASE))
    assert rep.violations == []
    # On request: B asked for L on day 2 and is off (3). Off request: C asked not to work E on day 3 (5).
    # Cover: E on day 3 needs 2 and has 1, under weight 100. Nothing is over a listed cover.
    assert (rep.on_requests, rep.off_requests, rep.under_cover, rep.over_cover) == (3, 5, 100, 0)
    assert rep.objective == 108
    assert rep.feasible


def test_over_cover_is_penalised(mini):
    # B works E instead of L on days 0 and 1: E has 2 people against 1 on both days, L on day 0 has nobody.
    rep = check(mini, with_row("B", "E E - - E E -"))
    assert rep.violations == []
    assert rep.over_cover == 2
    assert rep.under_cover == 200


@pytest.mark.parametrize(
    "staff,row,expected",
    [
        ("B", "L E - - E E -", "cannot follow L"),
        ("B", "L L - - L E -", "3 L shifts, most is 2"),
        ("A", "E - - - - - -", "480 minutes, least is 960"),
        ("A", "E E E E - - -", "4 shifts in a row from day 0, most is 3"),
        ("B", "L L - - E - -", "1 shifts in a row from day 4, least is 2"),
        ("B", "L L - E E - -", "1 days off in a row from day 2, least is 2"),
        ("A", "E E E - E - -", "works on day 4, a day off"),
    ],
)
def test_each_rule(mini, staff, row, expected):
    rep = check(mini, with_row(staff, row))
    assert any(expected in v for v in rep.violations), rep.violations
    assert not rep.feasible


def test_weekend_limit(mini):
    tight = dataclasses.replace(mini.staff_by_id()["B"], max_weekends=0)
    inst = dataclasses.replace(mini, staff=[tight if s.id == "B" else s for s in mini.staff])
    rep = check(inst, roster(BASE))
    assert rep.violations == ["B: 1 weekends worked, most is 0"]


def test_runs_touching_the_horizon_edges_are_not_too_short(mini):
    # One shift on day 0: the benchmark assumes unlimited shifts before the horizon, so the run is not too short.
    rep = check(mini, with_row("B", "L - - - E E L"))
    assert rep.violations == []


def test_max_run_counts_from_horizon_start(mini):
    # The day before the horizon is a day off, so four shifts from day 0 are four in a row.
    rep = check(mini, with_row("C", "- - E E E E E"))
    assert rep.violations == []  # C may work 5 in a row
    rep = check(mini, with_row("A", "E E E E - - -"))
    assert any("most is 3" in v for v in rep.violations)


def test_reads_xml_roster_and_flags_two_shifts_on_a_day(mini, tmp_path):
    f = tmp_path / "r.roster"
    f.write_text(
        '<?xml version="1.0" encoding="UTF-8"?><Roster>'
        '<Employee ID="A"><Assign><Day>0</Day><Shift>E</Shift></Assign><Assign><Day>1</Day><Shift>E</Shift></Assign>'
        "<Assign><Day>2</Day><Shift>E</Shift></Assign></Employee>"
        '<Employee ID="B"><Assign><Day>0</Day><Shift>L</Shift></Assign><Assign><Day>1</Day><Shift>L</Shift></Assign>'
        "<Assign><Day>4</Day><Shift>E</Shift></Assign><Assign><Day>5</Day><Shift>E</Shift></Assign></Employee>"
        '<Employee ID="C"><Assign><Day>3</Day><Shift>E</Shift></Assign></Employee></Roster>'
    )
    r = read_roster_xml(f, mini)
    assert r.assign == roster(BASE).assign
    assert check(mini, r).objective == 108

    f.write_text(
        '<Roster><Employee ID="C"><Assign><Day>3</Day><Shift>E</Shift></Assign>'
        "<Assign><Day>3</Day><Shift>L</Shift></Assign></Employee></Roster>"
    )
    r = read_roster_xml(f, mini)
    assert r.clashes == [("C", 3)]
    assert "C has two shifts on day 3" in check(mini, r).violations


def test_xml_rejects_unknown_shift(mini, tmp_path):
    f = tmp_path / "r.roster"
    f.write_text('<Roster><Employee ID="A"><Assign><Day>0</Day><Shift>X</Shift></Assign></Employee></Roster>')
    with pytest.raises(ValueError, match="unknown shift"):
        read_roster_xml(f, mini)

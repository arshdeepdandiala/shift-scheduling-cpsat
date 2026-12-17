import pytest

from shiftsched.instance import parse_instance


def test_parses_every_section(mini):
    assert mini.name == "mini"
    assert mini.horizon == 7
    assert list(mini.shifts) == ["E", "L"]
    assert mini.shifts["L"].cannot_follow == {"E"}
    assert mini.shifts["E"].cannot_follow == frozenset()
    a = mini.staff_by_id()["A"]
    assert a.max_shifts == {"E": 7, "L": 7}
    assert (a.max_minutes, a.min_minutes) == (2400, 960)
    assert (a.max_consecutive_shifts, a.min_consecutive_shifts, a.min_consecutive_days_off) == (3, 2, 2)
    assert a.max_weekends == 1
    assert mini.days_off == {"A": {4}, "B": frozenset(), "C": {0, 1}}
    assert [(r.staff, r.day, r.shift, r.weight) for r in mini.on_requests] == [("A", 0, "E", 2), ("B", 2, "L", 3)]
    assert [(r.staff, r.day, r.shift, r.weight) for r in mini.off_requests] == [("C", 3, "E", 5)]
    assert mini.cover[(3, "E")].requirement == 2
    assert (mini.cover[(0, "L")].weight_under, mini.cover[(0, "L")].weight_over) == (100, 1)


def test_weekends_start_on_saturday(mini):
    assert mini.weekends == [(5, 6)]


def test_weekend_cut_by_horizon():
    text = "SECTION_HORIZON\n13\nSECTION_SHIFTS\nD,480,\nSECTION_STAFF\nA,D=13,9999,0,9,1,1,9\n"
    text += "SECTION_DAYS_OFF\nSECTION_SHIFT_ON_REQUESTS\nSECTION_SHIFT_OFF_REQUESTS\nSECTION_COVER\n"
    assert parse_instance(text).weekends == [(5, 6), (12,)]


def test_rejects_unknown_shift_in_rotation():
    text = "SECTION_HORIZON\n7\nSECTION_SHIFTS\nD,480,X\nSECTION_STAFF\nSECTION_DAYS_OFF\n"
    text += "SECTION_SHIFT_ON_REQUESTS\nSECTION_SHIFT_OFF_REQUESTS\nSECTION_COVER\n"
    with pytest.raises(ValueError, match="unknown shifts"):
        parse_instance(text)


def test_rejects_missing_section():
    with pytest.raises(ValueError, match="missing sections"):
        parse_instance("SECTION_HORIZON\n7\n")

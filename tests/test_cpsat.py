"""The CP-SAT yardstick on the mini instance: it must prove the optimum and agree with the checker."""

import pytest

from shiftsched.checker import check
from shiftsched.cli import main
from shiftsched.cpsat import solve_cpsat
from shiftsched.instance import read_instance
from shiftsched.roster import read_roster_xml


def test_proves_the_mini_optimum(mini):
    res = solve_cpsat(mini, time_limit=30, workers=1)
    assert res.status == "optimal"
    assert res.feasible
    assert res.objective == 8
    assert res.bound == pytest.approx(8)
    assert check(mini, res.roster).objective == 8


def test_cli_writes_a_roster_the_checker_reads(mini_path, tmp_path, capsys):
    out = tmp_path / "mini.cpsat.roster"
    assert main(["cpsat", "--instance", str(mini_path), "--time", "30", "--workers", "1", "--out", str(out)]) == 0
    line = capsys.readouterr().out.splitlines()[0]
    assert "objective=8" in line and "legal=1" in line and "status=optimal" in line
    inst = read_instance(mini_path)
    assert check(inst, read_roster_xml(out, inst)).objective == 8

"""Checks on the real benchmark files. They need `python data/get_curtois.py`; CI runs that in its data job.

Without the files these tests are skipped, unless SHIFTSCHED_REQUIRE_DATA=1, when they fail instead.
"""

import csv
import os
import re
from pathlib import Path

import pytest

from shiftsched.checker import check
from shiftsched.instance import read_instance
from shiftsched.roster import read_roster_xml

ROOT = Path(__file__).resolve().parents[1]
DATA = Path(os.environ.get("SHIFTSCHED_DATA", ROOT / "data" / "curtois"))
BEST = {row["instance"]: row for row in csv.DictReader((ROOT / "data" / "best_known.csv").open())}

if not (DATA / "instances").is_dir():
    if os.environ.get("SHIFTSCHED_REQUIRE_DATA") == "1":
        raise RuntimeError(f"benchmark files not found in {DATA}; run data/get_curtois.py")
    pytest.skip("benchmark files not downloaded", allow_module_level=True)

pytestmark = pytest.mark.curtois

SOLUTION = re.compile(r"^(Instance\d+)\.Solution\.(\d+)\.roster$")
SOLUTIONS = sorted(p for p in (DATA / "solutions").glob("*.roster") if SOLUTION.match(p.name))


@pytest.mark.parametrize("name", sorted(BEST, key=lambda n: int(n[8:])))
def test_instance_matches_published_size(name):
    inst = read_instance(DATA / "instances" / f"{name}.txt")
    row = BEST[name]
    assert inst.horizon == 7 * int(row["weeks"])
    assert len(inst.staff) == int(row["employees"])
    assert len(inst.shifts) == int(row["shift_types"])


def test_solution_files_found():
    assert len(SOLUTIONS) >= 24


@pytest.mark.parametrize("path", SOLUTIONS, ids=lambda p: p.name)
def test_checker_reproduces_published_solution_value(path):
    name, value = SOLUTION.match(path.name).groups()
    inst = read_instance(DATA / "instances" / f"{name}.txt")
    rep = check(inst, read_roster_xml(path, inst))
    assert rep.violations == []
    assert rep.objective == int(value), rep.summary()
    assert rep.objective >= int(BEST[name]["lower_bound"])

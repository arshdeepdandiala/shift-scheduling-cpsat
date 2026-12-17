"""Staff rostering with labour rules: the instance reader, the independent checker and the CP-SAT yardstick.

The main method, a tabu search, is in C++ under solver/; it reads the same instance files and writes rosters in the
benchmark's XML format, which `read_roster_xml` and `check` read back.
"""

from shiftsched.checker import CheckReport, check
from shiftsched.instance import Instance, Shift, Staff, parse_instance, read_instance
from shiftsched.result import SolveResult
from shiftsched.roster import Roster, read_roster_xml, write_roster_xml

__all__ = [
    "CheckReport",
    "Instance",
    "Roster",
    "Shift",
    "SolveResult",
    "Staff",
    "check",
    "parse_instance",
    "read_instance",
    "read_roster_xml",
    "write_roster_xml",
]

"""Staff rostering with labour rules and fairness, solved with OR-Tools CP-SAT."""

from shiftsched.checker import CheckReport, check
from shiftsched.instance import Instance, Shift, Staff, parse_instance, read_instance
from shiftsched.roster import Roster, read_roster_xml

__all__ = [
    "CheckReport",
    "Instance",
    "Roster",
    "Shift",
    "Staff",
    "check",
    "parse_instance",
    "read_instance",
    "read_roster_xml",
]

"""Rosters: which shift each employee works on each day (None for a day off)."""

from __future__ import annotations

import xml.etree.ElementTree as ET
from dataclasses import dataclass, field
from pathlib import Path

from shiftsched.instance import Instance


@dataclass
class Roster:
    """`assign[staff][day]` is a shift id or None. `clashes` records any (staff, day) given two shifts on read."""

    assign: dict[str, list[str | None]]
    clashes: list[tuple[str, int]] = field(default_factory=list)

    @classmethod
    def empty(cls, instance: Instance) -> Roster:
        return cls({s.id: [None] * instance.horizon for s in instance.staff})

    def works(self, staff: str, day: int) -> bool:
        return self.assign[staff][day] is not None

    def grid(self) -> str:
        """Tab-separated grid, one row per employee, blank for a day off."""
        return "\n".join("\t".join([sid, *(s or "" for s in row)]) for sid, row in self.assign.items())


def write_roster_xml(roster: Roster, path: str | Path, instance_name: str = "") -> None:
    """Write a roster in the benchmark's XML format, so the published tools and `read_roster_xml` can read it."""
    root = ET.Element("Roster")
    if instance_name:
        ET.SubElement(root, "SchedulingPeriodFile").text = f"{instance_name}.ros"
    for sid, row in roster.assign.items():
        emp = ET.SubElement(root, "Employee", ID=sid)
        for day, shift in enumerate(row):
            if shift is not None:
                a = ET.SubElement(emp, "Assign")
                ET.SubElement(a, "Day").text = str(day)
                ET.SubElement(a, "Shift").text = shift
    ET.indent(root)
    ET.ElementTree(root).write(Path(path), encoding="utf-8", xml_declaration=True)


def read_roster_xml(path: str | Path, instance: Instance) -> Roster:
    """Read a solution in the benchmark's XML roster format (<Employee ID><Assign><Day><Shift>)."""
    root = ET.parse(Path(path)).getroot()
    roster = Roster.empty(instance)
    for emp in root.iter("Employee"):
        sid = emp.get("ID")
        if sid not in roster.assign:
            raise ValueError(f"roster names unknown staff {sid!r}")
        for a in emp.iter("Assign"):
            day = int(a.findtext("Day", "").strip())
            shift = a.findtext("Shift", "").strip()
            if not 0 <= day < instance.horizon:
                raise ValueError(f"day {day} outside the horizon for staff {sid}")
            if shift not in instance.shifts:
                raise ValueError(f"unknown shift {shift!r} for staff {sid}")
            if roster.assign[sid][day] is not None:
                roster.clashes.append((sid, day))
            roster.assign[sid][day] = shift
    return roster

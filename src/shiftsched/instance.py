"""Instances in the text format of the Curtois and Qu (2014) staff scheduling benchmark.

The format is described at schedulingbenchmarks.org (Nurse Rostering Instances 1..24). A file has the sections
SECTION_HORIZON, SECTION_SHIFTS, SECTION_STAFF, SECTION_DAYS_OFF, SECTION_SHIFT_ON_REQUESTS,
SECTION_SHIFT_OFF_REQUESTS and SECTION_COVER. Lines starting with # are comments. Every horizon starts on a Monday
and days are numbered from zero.
"""

from __future__ import annotations

from dataclasses import dataclass, field
from pathlib import Path

SECTIONS = (
    "SECTION_HORIZON",
    "SECTION_SHIFTS",
    "SECTION_STAFF",
    "SECTION_DAYS_OFF",
    "SECTION_SHIFT_ON_REQUESTS",
    "SECTION_SHIFT_OFF_REQUESTS",
    "SECTION_COVER",
)


@dataclass(frozen=True)
class Shift:
    """A shift type. `cannot_follow` holds the shift types that may not be worked on the next day."""

    id: str
    minutes: int
    cannot_follow: frozenset[str]


@dataclass(frozen=True)
class Staff:
    """One employee's contract limits."""

    id: str
    max_shifts: dict[str, int]
    max_minutes: int
    min_minutes: int
    max_consecutive_shifts: int
    min_consecutive_shifts: int
    min_consecutive_days_off: int
    max_weekends: int


@dataclass(frozen=True)
class Request:
    """A wish to work (on request) or not to work (off request) a shift on a day, with its penalty weight."""

    staff: str
    day: int
    shift: str
    weight: int


@dataclass(frozen=True)
class Cover:
    """Preferred number of people on a shift and the penalty per person under or over it."""

    requirement: int
    weight_under: int
    weight_over: int


@dataclass
class Instance:
    name: str
    horizon: int
    shifts: dict[str, Shift]
    staff: list[Staff]
    days_off: dict[str, frozenset[int]]
    on_requests: list[Request] = field(default_factory=list)
    off_requests: list[Request] = field(default_factory=list)
    cover: dict[tuple[int, str], Cover] = field(default_factory=dict)

    @property
    def weekends(self) -> list[tuple[int, ...]]:
        """Saturday and Sunday day indexes of each weekend inside the horizon (day 0 is a Monday)."""
        out = []
        for saturday in range(5, self.horizon, 7):
            out.append(tuple(d for d in (saturday, saturday + 1) if d < self.horizon))
        return out

    def staff_by_id(self) -> dict[str, Staff]:
        return {s.id: s for s in self.staff}


def _sections(text: str) -> dict[str, list[str]]:
    out: dict[str, list[str]] = {}
    current: str | None = None
    for raw in text.splitlines():
        line = raw.strip()
        if not line or line.startswith("#"):
            continue
        if line.startswith("SECTION_"):
            if line not in SECTIONS:
                raise ValueError(f"unknown section {line!r}")
            current = line
            out[current] = []
            continue
        if current is None:
            raise ValueError(f"data before the first section: {line!r}")
        out[current].append(line)
    missing = [s for s in SECTIONS if s not in out]
    if missing:
        raise ValueError(f"missing sections: {', '.join(missing)}")
    return out


def _fields(line: str, n: int) -> list[str]:
    parts = [p.strip() for p in line.split(",")]
    if len(parts) != n:
        raise ValueError(f"expected {n} fields, got {len(parts)}: {line!r}")
    return parts


def parse_instance(text: str, name: str = "instance") -> Instance:
    sec = _sections(text)

    if len(sec["SECTION_HORIZON"]) != 1:
        raise ValueError("SECTION_HORIZON must hold one value")
    horizon = int(sec["SECTION_HORIZON"][0])

    shifts: dict[str, Shift] = {}
    for line in sec["SECTION_SHIFTS"]:
        sid, minutes, follow = _fields(line, 3)
        cannot = frozenset(s for s in follow.split("|") if s)
        shifts[sid] = Shift(sid, int(minutes), cannot)
    for s in shifts.values():
        unknown = s.cannot_follow - shifts.keys()
        if unknown:
            raise ValueError(f"shift {s.id} names unknown shifts {sorted(unknown)}")

    staff: list[Staff] = []
    for line in sec["SECTION_STAFF"]:
        sid, max_shifts, max_min, min_min, max_cons, min_cons, min_off, max_wk = _fields(line, 8)
        limits: dict[str, int] = {}
        for item in max_shifts.split("|"):
            shift, value = item.split("=")
            if shift not in shifts:
                raise ValueError(f"staff {sid} limits unknown shift {shift}")
            limits[shift] = int(value)
        staff.append(
            Staff(sid, limits, int(max_min), int(min_min), int(max_cons), int(min_cons), int(min_off), int(max_wk))
        )
    staff_ids = {s.id for s in staff}

    days_off: dict[str, frozenset[int]] = {s.id: frozenset() for s in staff}
    for line in sec["SECTION_DAYS_OFF"]:
        parts = [p.strip() for p in line.split(",")]
        if parts[0] not in staff_ids:
            raise ValueError(f"days off for unknown staff {parts[0]}")
        days_off[parts[0]] = days_off[parts[0]] | {int(p) for p in parts[1:] if p}

    def requests(lines: list[str]) -> list[Request]:
        out = []
        for line in lines:
            sid, day, shift, weight = _fields(line, 4)
            if sid not in staff_ids or shift not in shifts:
                raise ValueError(f"request names unknown staff or shift: {line!r}")
            out.append(Request(sid, int(day), shift, int(weight)))
        return out

    cover: dict[tuple[int, str], Cover] = {}
    for line in sec["SECTION_COVER"]:
        day, shift, req, under, over = _fields(line, 5)
        if shift not in shifts:
            raise ValueError(f"cover for unknown shift: {line!r}")
        cover[(int(day), shift)] = Cover(int(req), int(under), int(over))

    return Instance(
        name=name,
        horizon=horizon,
        shifts=shifts,
        staff=staff,
        days_off=days_off,
        on_requests=requests(sec["SECTION_SHIFT_ON_REQUESTS"]),
        off_requests=requests(sec["SECTION_SHIFT_OFF_REQUESTS"]),
        cover=cover,
    )


def read_instance(path: str | Path) -> Instance:
    path = Path(path)
    return parse_instance(path.read_text(encoding="utf-8"), name=path.stem)

"""Download the Curtois and Qu (2014) staff scheduling instances and solutions, check them and unpack them.

Source: https://www.schedulingbenchmarks.org/nrp/ (Instances 1-24). The site states no licence for redistribution,
so the files are fetched here and never committed. Usage:

    python data/get_curtois.py [--dest data/curtois]

Result: <dest>/instances/InstanceN.txt (and .ros) and <dest>/solutions/*.roster.
"""

from __future__ import annotations

import argparse
import hashlib
import shutil
import sys
import tempfile
import urllib.request
import zipfile
from pathlib import Path

BASE = "https://www.schedulingbenchmarks.org/nrp/data/"
FILES = {
    "instances1_24.zip": "43e0036d9111e352cfbc42d0f351a5a150e3d467b5366cc4176e9726515d01a7",
    "instances1_24solutions.zip": "0ef6ad52f6bc0143693406a6b5c9075cb0ab54556cb1be975e1c612197b265ed",
}


def sha256(path: Path) -> str:
    h = hashlib.sha256()
    with path.open("rb") as f:
        for block in iter(lambda: f.read(1 << 20), b""):
            h.update(block)
    return h.hexdigest()


def fetch(name: str, into: Path) -> Path:
    target = into / name
    with urllib.request.urlopen(BASE + name, timeout=120) as r, target.open("wb") as f:
        shutil.copyfileobj(r, f)
    got = sha256(target)
    if got != FILES[name]:
        raise SystemExit(f"checksum mismatch for {name}: got {got}, expected {FILES[name]}")
    return target


def unpack(zpath: Path, dest: Path, keep: tuple[str, ...]) -> int:
    n = 0
    with zipfile.ZipFile(zpath) as z:
        for info in z.infolist():
            name = Path(info.filename).name
            if info.is_dir() or not name.endswith(keep):
                continue
            # Only the base name is used, so no path from inside the archive reaches the file system.
            with z.open(info) as src, (dest / name).open("wb") as out:
                shutil.copyfileobj(src, out)
            n += 1
    return n


def main(argv: list[str] | None = None) -> int:
    p = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    p.add_argument("--dest", type=Path, default=Path(__file__).resolve().parent / "curtois")
    args = p.parse_args(argv)
    inst_dir, sol_dir = args.dest / "instances", args.dest / "solutions"
    inst_dir.mkdir(parents=True, exist_ok=True)
    sol_dir.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory() as tmp:
        tmp_path = Path(tmp)
        n_inst = unpack(fetch("instances1_24.zip", tmp_path), inst_dir, (".txt", ".ros"))
        n_sol = unpack(fetch("instances1_24solutions.zip", tmp_path), sol_dir, (".roster",))
    print(f"{n_inst} instance files in {inst_dir}, {n_sol} solution files in {sol_dir}")
    if n_inst != 48:
        print("expected 48 instance files (24 .txt and 24 .ros)", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    raise SystemExit(main())

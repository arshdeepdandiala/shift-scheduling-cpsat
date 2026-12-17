# Shift scheduling with tabu search

Staff rostering with labour rules and fairness, solved with a tabu search written in C++20 and compared with the
supervisor's greedy rule, Google OR-Tools CP-SAT and the published optima of the Curtois and Qu benchmark.

Status: search core built (milestone M2 of [`docs/plan.md`](docs/plan.md)); the tabu search comes next. This README is
rewritten in the portfolio layout when the repo ships.

## How to run so far

```bash
# C++ search: scorer, greedy and hill climbing (CMake 3.24+, a C++20 compiler, Ninja)
cmake --preset dev && cmake --build --preset dev && ctest --preset dev
build/dev/roster solve tests/data/mini.txt --method hill --time 1 --out mini.roster

# Python checker, which scores every roster independently
pip install -e ".[dev]" && pytest -q
shiftsched check --instance tests/data/mini.txt --roster mini.roster

# Real benchmark files, then the C++ scores checked against the Python checker
python data/get_curtois.py
cmake --preset release && cmake --build --preset release
python scripts/crosscheck.py --roster build/release/roster --instances 1-12 --time 2
```

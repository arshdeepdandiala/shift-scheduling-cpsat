# Plan v2: shift scheduling with a tabu search of my own

Status: plan v2 for review. v1 put CP-SAT first; v2 makes a metaheuristic written in this repo the main method and
keeps CP-SAT only as a yardstick. M1 (parser, checker, benchmark data job) is merged and carries over unchanged.

This is breadth repo 2 of 3. The breadth repos exist to show algorithm engineering beyond calling a solver. The
vehicle routing repo does that with ALNS and simulated annealing; this repo does it with **tabu search**, the other
classic method for scheduling problems, on a public rostering benchmark where proven optima exist. The question it
answers is: **how close does a tabu search I designed get to the proven optimum, how much better is it than the greedy
rule a scheduler would use, how does it compare with an off-the-shelf solver (CP-SAT) given the same time, and what
does a fair roster cost?**

## What changed from v1

| | v1 | v2 |
| --- | --- | --- |
| Main method | CP-SAT model | Tabu search written in this repo (section 3.2) |
| CP-SAT | The method | Yardstick only: proven optima on small instances, equal-time comparison on large ones |
| Baselines | Greedy, greedy + local search | Greedy (current practice), hill climbing, CP-SAT, published best known |
| Language | Python | Search in C++20; Python keeps the parser, the independent checker, CP-SAT and the experiment scripts |
| What the repo shows | Modelling for a CP solver | Search design: neighbourhoods, fast move scoring, tabu memory, adaptive penalties, ablation |

## 1. Business problem

A fulfilment centre runs three 8-hour shifts a day, seven days a week, with about 40 staff on full-time and part-time
contracts. Each shift needs a target number of people, which follows the order profile of the week. Staff have days
they cannot work and shifts they would like or would rather avoid. Today a supervisor builds the four-week roster in
a spreadsheet: fill each shift with whoever is free and has the fewest hours so far, then patch the gaps.

**Question:** who works which shift on which day, so that every labour rule holds, cover is as close to target as
possible and staff requests are met where they can be? How many under-staffed shifts and broken requests does the
search remove compared with the spreadsheet rule, and how much does it cost to also share nights and weekends evenly?

Two data sources, both public or generated:

- **Benchmark:** the 24 staff scheduling instances of Curtois and Qu (2014), from schedulingbenchmarks.org. They range
  from 8 staff over 2 weeks to 150 staff over 52 weeks, with 1 to 32 shift types. The site publishes the best known
  solution and lower bound for each; instances 1 to 23 are proven optimal and instance 24 is within 1 of its bound.
  That gives an honest gap for every result. The files are downloaded by a script with checksums and are not
  committed, because the site states no licence for redistribution. The download, the checker tests against the
  published rosters and the benchmark runs happen in GitHub Actions (section 3.6).
- **Business case:** a synthetic fulfilment centre from a documented, seeded generator (`data/make_warehouse.py`),
  with Ontario labour rules and fairness measures added on top of the benchmark model. No employer data is used.

## 2. Mathematical formulation

The benchmark model is the one published by Curtois and Qu (2014). The business case adds the rules in section 2.4.

### 2.1 Sets and parameters

| Symbol | Meaning | Unit |
| --- | --- | --- |
| $I$ | employees | |
| $D = \{0,\dots,h-1\}$ | days of the horizon (always starts on a Monday) | day |
| $T$ | shift types | |
| $R_t \subseteq T$ | shift types that cannot follow $t$ on the next day (rest) | |
| $W$ | weekends of the horizon (Saturday and Sunday) | |
| $l_t$ | length of shift $t$ | minutes |
| $m^{\max}_{it}$ | most shifts of type $t$ employee $i$ may work | shifts |
| $b^{\min}_i, b^{\max}_i$ | least and most total work time of employee $i$ | minutes |
| $c^{\min}_i, c^{\max}_i$ | least and most consecutive days on shift | days |
| $o^{\min}_i$ | least consecutive days off | days |
| $a^{\max}_i$ | most weekends worked | weekends |
| $N_i \subseteq D$ | days employee $i$ cannot work | |
| $q_{idt}, p_{idt}$ | penalty if a shift-on request is not met / a shift-off request is not met | points |
| $u_{dt}$ | preferred cover of shift $t$ on day $d$ | people |
| $v^{\min}_{dt}, v^{\max}_{dt}$ | penalty per person under / over the preferred cover | points |

### 2.2 Decision variables

| Variable | Meaning |
| --- | --- |
| $x_{idt} \in \{0,1\}$ | employee $i$ works shift $t$ on day $d$ |
| $k_{iw} \in \{0,1\}$ | employee $i$ works on weekend $w$ |
| $y_{dt}, z_{dt} \ge 0$ | people under / over the preferred cover |

### 2.3 Model

```math
\min\ \sum_{i,d,t} q_{idt}\,(1 - x_{idt}) \;+\; \sum_{i,d,t} p_{idt}\, x_{idt} \;+\; \sum_{d,t} \left( v^{\min}_{dt}\, y_{dt} + v^{\max}_{dt}\, z_{dt} \right)
```

```math
\begin{aligned}
&\text{(1) One shift a day} && \textstyle\sum_t x_{idt} \le 1 && \forall i, d \\
&\text{(2) Rest} && x_{idt} + x_{i,d+1,t'} \le 1 && \forall i, d, t,\ t' \in R_t \\
&\text{(3) Shift limits} && \textstyle\sum_d x_{idt} \le m^{\max}_{it} && \forall i, t \\
&\text{(4) Work time} && b^{\min}_i \le \textstyle\sum_{d,t} l_t\, x_{idt} \le b^{\max}_i && \forall i \\
&\text{(5) Max run} && \textstyle\sum_{j=d}^{d+c^{\max}_i} \sum_t x_{ijt} \le c^{\max}_i && \forall i, d \\
&\text{(6) Min run, (7) min days off} && \text{forbidden on/off patterns shorter than } c^{\min}_i,\ o^{\min}_i && \forall i \\
&\text{(8) Weekends} && \textstyle\sum_w k_{iw} \le a^{\max}_i,\quad k_{iw} \ge \sum_t x_{idt}\ \ \forall d \in w && \forall i \\
&\text{(9) Days off} && x_{idt} = 0 && \forall i,\ d \in N_i,\ t \\
&\text{(10) Cover} && \textstyle\sum_i x_{idt} - z_{dt} + y_{dt} = u_{dt} && \forall d, t
\end{aligned}
```

Constraints (1) to (9) are hard and (10) is soft through the penalties. Rules (5) to (7) follow the format guide at
the horizon ends: the days just outside the horizon count as days off for (2) and (5), and a run that touches either
end is never too short for (6) and (7). The variable names carry into the code: `Instance.cover` is $u$, the roster's
assignment is $x$. The tabu search works on this model directly (section 3.2); CP-SAT solves it as written (section
3.4).

### 2.4 Business case additions

**The centre** (`data/make_warehouse.py`, seed 1; every number made up): 4 weeks from a Monday; shifts day 07–15,
evening 15–23 and night 23–07; 28 full-time staff (16 to 20 shifts) and 12 part-time staff (8 to 10 shifts), 6 of the
full-time staff never on nights. At most 6 shifts in a row, at least 2 shifts and 2 days off in a row, at most 2 of the
4 weekends for full-time staff and 3 for part-time staff. Cover follows the week's order profile and comes to 97% of
what the staff can work. Costs are ten times the benchmark's scale: a missing person 1000 points, an extra person 10,
a request 10 to 30. The instance file is the benchmark format with two optional sections added:
`SECTION_SHIFT_TIMES` (start minute and an unpopular flag per shift) and `SECTION_ONTARIO` (`MaxWeeklyMinutes`,
`WeeklyRest`, `FullTimeMinutes`). The benchmark instances have neither, so nothing changes for them.

**Ontario labour rules** (Employment Standards Act, hours of work; the guide notes industry exemptions, and this is a
model, not legal advice):

- At most 8 hours a day and 48 hours a week. Shifts are 8 hours, so the daily limit holds by construction. Weekly:
  for each Monday–Sunday week $w$, $\sum_{d \in w}\sum_t \ell_t x_{idt} \le 2880$ minutes, each shift counted on the
  day it starts. Measured as the minutes over the limit.
- 11 consecutive hours off each day. Modelled as at least 11 hours between the end of one shift and the start of the
  next, which also covers the 8-hours-between-shifts rule. With these shift times it forbids evening→day and
  night→day or evening on the next day; $R_t$ is generated from shift times, not typed in.
- 24 consecutive hours off in each work week, **or** 48 consecutive hours off in every two consecutive weeks. Checked
  per block of two weeks (weeks 1–2, 3–4): the block passes if each of its weeks has a stretch of 24 hours off, or
  the block has a stretch of 48 hours off. A last week with no partner needs 24 hours. Measured as the number of
  blocks that fail. Shifts are placed on a minute clock (day $d$ starts at minute $1440d$); a night that starts on
  Sunday ends in the next week. The test is exact: if a long enough stretch off exists, one starts at the start of
  the window or at the end of a shift, so only those starts are tried (in the C++ scorer, the Python checker, which
  computes it a different way, and the CP-SAT model).

In the search, each of these is one more hard-rule family with its own penalty weight (section 3.2), so adding a rule
is one function and its delta, not a new algorithm.

**Fairness.** Nights and any shift on a Saturday or Sunday are the unpopular ones. For employee $i$, $u_i$ is the
number of days with an unpopular shift, scaled to a full-time contract by
$c_i = \mathrm{round}(100 \cdot F / M_i)$, where $F$ is the full-time contract in minutes and $M_i$ the employee's most
minutes. Fairness is the spread $S = \max_i c_i u_i - \min_i c_i u_i$, in 0.01 unpopular shifts. Everyone minimises
$C + \mu S$, where $C$ is the benchmark-style cost and $\mu$ is set on the command line (`--fairness`); at $\mu = 10$
one shift of spread costs as much as one missing person. Sweeping $\mu$ traces the price of fairness (cost against
spread). CP-SAT solves the same objective, with the spread as max and min equalities, as a check on the curve.

The spread only moves when the employee at the top or bottom changes, so most moves that even out unpopular shifts
score zero on it and the tabu search cannot see them. Two additions were built for that: a share of candidate moves
(10%) that swap one day between an employee near the top and one near the bottom, and a guide term
$\mu \sum_i (c_i u_i)^2 / 10^4$ added to each move's value but never to the cost. The first full M5 run (3 seeds,
weight 5) found the guide made results worse, so it is off by default (`--fairness-guide` turns it on). That default
was picked from the same ablation the M5 results report, so the ablation is measured again with fresh seeds.

## 3. Approach and why

### 3.1 Why a metaheuristic here

Rostering has many hard rules that interact along each employee's sequence of days (runs, rest, weekends). An exact
solver handles small instances well and proves optimality, which makes it the right yardstick, but its model grows
with staff × days × shift types, and the largest instances (150 staff, 52 weeks, 32 shift types) are where exact
methods struggle. A local search that only ever touches a few days of one or two employees scales with the size of a
move, not the size of the instance. The aim is to show that trade-off with numbers, not to assume it.

### 3.2 The tabu search (main method)

**Representation.** One string per employee of length $h$ over $T \cup \{\text{off}\}$. This makes rule (1) hold by
construction and keeps every other rule local to one employee's string, except cover, which is a count per day and
shift.

**Scoring.** The search minimises

```math
f(x) = \text{cost}(x) + \sum_{r} \lambda_r\, V_r(x)
```

where cost is the benchmark objective and $V_r$ is the amount by which hard-rule family $r$ is broken (shifts over a
limit, minutes outside the range, days a run is too long or too short, weekends over, worked days off, rest breaks).
Only a roster with $V_r = 0$ for all $r$ can be reported as a result. Each employee keeps running totals (minutes,
shifts per type, weekends), and a move re-scores only the runs it touches, so a move costs time proportional to its
length, not to $h$. A property test checks the fast score against a full recomputation on random moves, and every
reported roster is scored again by the Python checker.

**Neighbourhoods.**

| Move | What it does | Why it is needed |
| --- | --- | --- |
| N1 change | One employee, one day: to another shift, to off, or from off | Fixes cover and requests one cell at a time |
| N2 swap | Two employees exchange their assignments on one day | Fixes requests and rule breaks without touching cover |
| N3 block swap | Two employees exchange assignments over $k$ consecutive days, $k \in \{2,\dots,7\}$ | Moves whole runs; single-cell moves cannot repair run-length rules without passing through worse rosters |
| N4 pair | One employee's shift moves to another day within a week (aimed at a short or over-full shift; a short shift is offered only to staff allowed to work that shift type) | Changes cover while keeping the employee's minutes and shift counts, which N1 alone breaks |
| N5 ruin and recreate | Clear one to three employees' rows, then re-plan each whole row by dynamic programming with the others fixed | Large moves the single-cell moves cannot reach; see below |
| N6 ejection chain (business case, `--chains`) | A short shift is taken by one employee, who gives up another shift or a whole other weekend; whatever is now short is taken by the next, up to four employees. Every link keeps a legal roster legal, and the chain is kept only if it lowers the score. Also run from the best roster before each restart | Added in M5: on the warehouse every employee near an open shift was at a limit (minutes, two weekends, rest), so filling it needs work to move along several people |

N1, N2 and N3 are cover-neutral or cover-breaking in a way that fights the minutes rule: an employee whose minutes
are near the minimum cannot drop a shift on a full day without breaking it. N4 and N5 were added in M3 after the
first benchmark run showed the search stuck with N1–N3 alone (average gap 43% on instances 1–12 at 5 s, three
instances with no legal roster at 20 s). N6 was added in M5, after the business case showed tabu search leaving one to three
people missing where CP-SAT found a roster with nobody missing. It is off by default so the M4 benchmark results
still reproduce from the code; the M5 results measure it with and without.

**Re-planning one employee (N5).** With every other row fixed, an employee's cost is a sum over days (the change in
cover cost from adding them to a cell, plus their requests), and their hard rules can be tracked day by day: the shift
the day before (rest), the length of the current run of shifts or days off and whether it touches the first day
(run rules), weekends worked, and minutes worked in units of the greatest common divisor of the shift lengths. Dynamic
programming over days with that state finds the cheapest row that keeps all of them. The limit on shifts of each type
is left out of the state and priced instead (Lagrangian relaxation): a type over its limit gets a price per shift and
the walk is repeated (prices are raised at most four times). Only reachable states are stored, so memory follows what is reachable. A unit
test lists every row on small instances and checks the walk finds the true best. Ruin and recreate takes a fixed share
of the work (counted, not timed, so a seeded run with a move limit is the same on any machine).

**Search.** Each iteration scores a candidate list of moves (N2/N3 on a few focus days chosen where cover is short,
N4 aimed at short and over-full shifts, a random sample of N1, and repair moves on employees who break a rule while
the roster is not legal), and takes the best move that is not tabu. A move is tabu if it
changes an (employee, day) cell changed in the last $\theta$ iterations, with $\theta$ drawn at random from a range
that scales with the number of employees; a tabu move is allowed if it gives a new best roster (aspiration).

**Adaptive penalties (strategic oscillation).** Every $K$ iterations each $\lambda_r$ is multiplied by $(1+\delta)$ if
rule $r$ is broken and divided by $(1+\delta)$ if it holds. This lets the search cross briefly through rosters that
break a rule to reach better legal ones, instead of fixing a huge penalty up front.

**Restarts.** After $L$ iterations without a new best, the search restarts from the best legal roster with a random
kick of block swaps. Seeded, so a run can be repeated exactly. Parameters ($\theta$ range, $K$, $\delta$, $L$, kick
size, candidate list size and mix, N5 share and size) are tuned on instances 1–6 only and then frozen for all 24, so the tuning does not leak into the results.

### 3.3 Language: C++20 for the search

The search does millions of small scoring steps, and on the largest instance a Python loop would typically be one to two
orders of magnitude slower, which would turn the comparison with CP-SAT (itself C++) into a comparison of languages. The
vehicle routing repo's set-up is reused: CMake presets, GoogleTest, Google Benchmark for the move-scoring hot path,
sanitizers in CI. Python keeps what it is good at: the parser and checker from M1, CP-SAT, and the experiment and
chart scripts. The two meet through files: the search reads the benchmark text format and writes rosters in the
benchmark's XML format, which the Python checker reads.

### 3.4 CP-SAT as the yardstick

The model in section 2.3 in OR-Tools CP-SAT (pinned 9.15.6755). It is used for three things only: proven optima and
lower bounds on the small instances, so the search has an exact gap there; an equal-time comparison on all 24; and a
check of the fairness curve on the business case. Two set-ups are reported, so the race is fair both ways: CP-SAT with
4 workers against the best of 4 tabu seeds run in parallel (same 4 cores), and CP-SAT with 1 worker against 1 tabu
run (same single core).

### 3.5 Baselines and comparison

| Method | Role |
| --- | --- |
| Greedy fill (supervisor's spreadsheet rule) | "Before": day by day, fill each shift with the free employee who has the fewest hours so far; may break rules that look ahead, and the checker counts them |
| Hill climbing | Greedy start, first improving N1/N2 move in a shuffled scan until none is left, then a restart from the best roster after a kick of random block swaps, until the time limit. Shows what the tabu memory and N3 add |
| **Tabu search (this repo)** | Section 3.2 |
| CP-SAT | Yardstick, section 3.4 |
| Published best known (Curtois and Qu, schedulingbenchmarks.org) | Proven optimum for instances 1–23, the gap reference |

An ablation on instances 7–15 switches off one part at a time (tabu memory, N3 block swaps, adaptive penalties,
restarts) to show what each one is worth. The published Gurobi and branch-and-price results in Curtois and Qu (2014)
are quoted for context only: different hardware and limits, so not a like-for-like race.

### 3.6 Where the benchmark runs

The benchmark site cannot be reached from the environment that writes this code, so the data never passes through
it. Two GitHub Actions workflows do the work in the open:

- **CI** (every push and pull request): ruff and pytest; C++ build with GCC and Clang, GoogleTest with sanitizers;
  then a job that downloads the 24 instances and published rosters (cached, checksums verified), runs the checker on
  the published rosters, and checks that the C++ scorer gives the same value as the checker on every one of them.
- **Benchmark** (runs when a branch named `bench/...` is pushed): downloads the data, runs the experiments split across
  parallel jobs and commits the result tables and charts back to that branch. The branch then goes up as a normal pull
  request, so every reported number comes from a public, logged run.

## 4. Milestones

| Milestone | Delivers | Done when |
| --- | --- | --- |
| **M1 core** (merged) | Python package, instance parser, roster checker, download script with checksums, CI with the data job | Done: the checker reproduces all 50 published rosters exactly |
| **M2 search core** | C++ instance reader, roster, fast scorer, greedy construction, N1–N3, hill climbing, CLI `roster solve` / `roster evaluate`, XML roster output | Fast score equals full recomputation on random moves; C++ score equals the Python checker on all 50 published rosters; greedy and hill climbing rosters pass the checker on 1–12 or their rule breaks are counted |
| **M3 tabu search + yardstick** | Tabu search with adaptive penalties and restarts, parameters tuned on 1–6; CP-SAT model in Python | Tabu finds a legal roster on every instance 1–19; CP-SAT proves 607 on instance 1; every roster passes the checker |
| **M4 experiments** | Benchmark workflow; all 24 instances at 120 s: tabu (5 seeds), hill climbing, greedy, CP-SAT (1 and 4 workers); time curve 30 / 120 / 600 s on three large instances; ablation | Results tables and 2 charts in `results/`, committed by the workflow; main run under 1 hour of wall time across parallel jobs |
| **M5 business case** | Warehouse generator, Ontario rules as rule families, fairness term, price of fairness sweep, cost of each labour rule (one switched off at a time) | Table and chart: under-staffed shifts and broken requests, greedy vs tabu vs CP-SAT; cost against spread for each $\mu$, committed by the Business case workflow |
| **M6 ship** | README in the portfolio layout, v1.0.0 release notes, career kit and website card | CI green, release notes |

## 5. Targets

- Checker and C++ scorer agree exactly on all published rosters (a hard gate before any result is reported).
- Tabu search: a legal roster on every instance 1–19 at 120 s; lower cost than greedy and hill climbing on every
  instance where they find a legal roster; average gap to the best known within 5% on instances 1–12, reported as it
  comes on 13–24.
- Against CP-SAT at equal time: reported per instance whatever the result. CP-SAT is expected to win or tie on the
  small instances it solves to optimality; the large instances are where the search has a chance, and the README will
  say plainly where it does not.
- Business case: under-staffed shifts and broken requests removed against the spreadsheet rule, and the extra cost of
  a fairer roster at each $\mu$, in plain numbers.

## 6. Out of scope (scope guard)

- Other metaheuristics (genetic algorithms, GRASP, ant colony). One method done properly, with an ablation, beats a
  zoo of half-tuned ones.
- Parallel search inside one run. Parallelism is only independent seeds.
- Multi-skill and multi-activity rostering, breaks inside shifts, demand forecasting, real-time rescheduling.
- A MIP comparison (HiGHS on the same model); the network design repo covers MIP decomposition.
- INRC-I and INRC-II competition instances.
- A web app or roster UI. Rosters are shown as a heat-map chart in the README.

## 7. Repo structure

```
shift-scheduling-cpsat/            (name: see open decision 1)
  CMakeLists.txt, CMakePresets.json, pyproject.toml, README.md, LICENSE
  solver/                          C++20 search
    include/roster/                instance.hpp, roster.hpp, scorer.hpp (full and per-move scoring),
                                   search_util.hpp, greedy.hpp, hill_climb.hpp, tabu.hpp
    src/, app/roster_cli.cpp
    tests/                         GoogleTest
    bench/                         Google Benchmark (move scoring)
  src/shiftsched/                  Python: instance.py, roster.py, checker.py (M1), cpsat.py, warehouse.py, cli.py
  data/                            get_curtois.py, best_known.csv, make_warehouse.py
  tests/                           pytest
  scripts/                         crosscheck.py, run_benchmark.py, run_business_case.py, plots.py
  results/                         tables and figures
  .github/workflows/ci.yml, benchmark.yml
```

## 8. Open decisions for review

Merging this plan accepts the recommended option on each.

1. **Repo name.** `shift-scheduling-cpsat` now names the yardstick, not the method. Recommended:
   `shift-scheduling-tabu` (problem plus method, like `vehicle-routing-alns`). A rename is made in the repo's
   Settings on GitHub and the old address redirects. Until a rename, the repo keeps its current name.
2. **Language of the search:** C++20 (recommended, section 3.3) or Python. Python is quicker to write but would make
   the CP-SAT comparison mostly about language speed.
3. **Main metaheuristic:** tabu search (recommended: a different method from the vehicle routing repo's ALNS and
   simulated annealing, and one named in OR job postings), or simulated annealing again.
4. **Business case:** a synthetic fulfilment centre with Ontario rules (decided in v1).
5. **Data access:** decided Dec 17 2026: GitHub Actions downloads the data and runs the benchmark (section 3.6).

## References

- Curtois, T. and Qu, R. (2014). Computational results on new staff scheduling benchmark instances. Technical report,
  ASAP Research Group, School of Computer Science, University of Nottingham.
- Burke, E. K. and Curtois, T. (2014). New approaches to nurse rostering benchmark instances. *European Journal of
  Operational Research* 237(1), 71–81.
- Glover, F. and Laguna, M. (1997). *Tabu Search*. Kluwer Academic Publishers.
- Gendreau, M., Hertz, A. and Laporte, G. (1994). A tabu search heuristic for the vehicle routing problem.
  *Management Science* 40(10), 1276–1290 (source of the adaptive penalty idea used in section 3.2).
- Ontario Ministry of Labour, Immigration, Training and Skills Development. Your guide to the Employment Standards
  Act: hours of work.
- Perron, L. and Didier, F. CP-SAT, Google OR-Tools.

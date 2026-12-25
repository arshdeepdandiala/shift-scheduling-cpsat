# shift-scheduling-cpsat

[![CI](https://github.com/arshdeepdandiala/shift-scheduling-cpsat/actions/workflows/ci.yml/badge.svg)](https://github.com/arshdeepdandiala/shift-scheduling-cpsat/actions/workflows/ci.yml)
[![C++20](https://img.shields.io/badge/C%2B%2B-20-blue.svg)](https://en.cppreference.com/w/cpp/20)
[![Python 3.11+](https://img.shields.io/badge/python-3.11%2B-blue.svg)](https://www.python.org/)
[![License: MIT](https://img.shields.io/badge/License-MIT-yellow.svg)](LICENSE)

Build four-week staff rosters that keep every labour rule, fill as many required shifts as possible and meet staff
requests, with a tabu search written from scratch in C++20. The project measures how close that search gets to the
proven optima of a public rostering benchmark, how it compares with Google OR-Tools CP-SAT on the same cores and time,
and what Ontario's labour rules and a fair share of nights and weekends cost a 40-person fulfilment centre.

> **Result (v1.1):** in 120 seconds per instance the search finds a legal roster on **23 of the 24** Curtois and Qu
> benchmark instances, where CP-SAT on the same 4 cores finds one on 19. Against CP-SAT it is better on **18**
> instances, tied on 4 and worse on 2. On a synthetic 40-person fulfilment centre under Ontario rules it leaves a
> median of **1 of 660** required shifts unfilled, where the supervisor's greedy rule leaves 40 and breaks 19 rules:
> about **$10,300 less overtime per four-week roster** (section 4.2). On the 12 smaller instances the typical
> instance is within 1.8% of the optimum, but the mean gap is 7.7%, short of the 5% target, because instance 8 sits
> at 52%.

## 1. Business problem

A fulfilment centre runs three 8-hour shifts a day, seven days a week, with about 40 staff on full-time and part-time
contracts. Each shift needs a set number of people, following the week's order profile. Staff have days they cannot
work and shifts they would like or would rather avoid. A supervisor builds the four-week roster in a spreadsheet: fill
each shift with whoever is free and has the fewest hours so far, then patch the gaps.

The question is who works which shift on which day, so that every labour rule holds, as few shifts as possible are
short-staffed and as many requests as possible are met. Then: how much does it cost to also share nights and weekends
evenly, and what does each labour rule cost in unfilled shifts?

## 2. Mathematical formulation

The staff scheduling model of Curtois and Qu (2014), with Ontario rules and a fairness term added for the business
case. The full plan, with every design decision, is in [`docs/plan.md`](docs/plan.md).

### Data

- **Benchmark:** the 24 staff scheduling instances of Curtois and Qu (2014), from 8 staff over 2 weeks to 150 staff
  over 52 weeks with 32 shift types. Instances 1 to 23 have proven optima and instance 24 is within 1 of its bound.
  `data/get_curtois.py` downloads them with checksums. They are not committed, because the site states no licence
  for redistribution, so the benchmark runs happen in GitHub Actions and every number comes from a logged run.
- **Business case:** a synthetic fulfilment centre from a seeded, documented script (`data/make_warehouse.py`): 40
  staff (28 full-time, 12 part-time), 28 days, day, evening and night shifts, 660 required shifts. No company data is
  used.

### Sets and indices

| Symbol | Meaning |
|---|---|
| $I$ | employees |
| $D = \{0,\dots,h-1\}$ | days of the horizon, starting on a Monday |
| $T$ | shift types |
| $W$ | weekends (Saturday and Sunday) |
| $R_t \subseteq T$ | shift types that cannot follow $t$ on the next day |
| $N_i \subseteq D$ | days employee $i$ cannot work |

### Parameters

| Symbol | Meaning | Unit |
|---|---|---|
| $l_t$ | length of shift $t$ | minutes |
| $m^{\max}_{it}$ | most shifts of type $t$ employee $i$ may work | shifts |
| $b^{\min}_i, b^{\max}_i$ | least and most total work time | minutes |
| $c^{\min}_i, c^{\max}_i$ | least and most consecutive days on shift | days |
| $o^{\min}_i$ | least consecutive days off | days |
| $a^{\max}_i$ | most weekends worked | weekends |
| $u_{dt}$ | required cover of shift $t$ on day $d$ | people |
| $v^{\min}_{dt}, v^{\max}_{dt}$ | penalty per person short of / over the cover | points |
| $q_{idt}, p_{idt}$ | penalty for a shift-on / shift-off request not met | points |
| $\mu$ | weight on the fairness spread | points per 0.01 shifts |

### Decision variables

| Symbol | Meaning |
|---|---|
| $x_{idt} \in \{0,1\}$ | 1 if employee $i$ works shift $t$ on day $d$ |
| $k_{iw} \in \{0,1\}$ | 1 if employee $i$ works on weekend $w$ |
| $y_{dt}, z_{dt} \ge 0$ | people short of / over the required cover |

### Model

```math
\min\ \sum_{i,d,t} q_{idt}(1 - x_{idt}) + \sum_{i,d,t} p_{idt}\, x_{idt} + \sum_{d,t} \left( v^{\min}_{dt} y_{dt} + v^{\max}_{dt} z_{dt} \right) + \mu S
```

```math
\begin{aligned}
&\text{(1) One shift a day} && \textstyle\sum_t x_{idt} \le 1 && \forall i, d \\
&\text{(2) Rest} && x_{idt} + x_{i,d+1,t'} \le 1 && \forall i, d, t,\ t' \in R_t \\
&\text{(3) Shift limits} && \textstyle\sum_d x_{idt} \le m^{\max}_{it} && \forall i, t \\
&\text{(4) Work time} && b^{\min}_i \le \textstyle\sum_{d,t} l_t x_{idt} \le b^{\max}_i && \forall i \\
&\text{(5) Max run} && \textstyle\sum_{j=d}^{d+c^{\max}_i} \sum_t x_{ijt} \le c^{\max}_i && \forall i, d \\
&\text{(6) Min run, min days off} && \text{no on or off stretch shorter than } c^{\min}_i \text{ or } o^{\min}_i && \forall i \\
&\text{(7) Weekends} && \textstyle\sum_w k_{iw} \le a^{\max}_i,\quad k_{iw} \ge \sum_t x_{idt}\ \ \forall d \in w && \forall i \\
&\text{(8) Days off} && x_{idt} = 0 && \forall i,\ d \in N_i,\ t \\
&\text{(9) Cover} && \textstyle\sum_i x_{idt} - z_{dt} + y_{dt} = u_{dt} && \forall d, t
\end{aligned}
```

Rules (1) to (8) are hard; cover (9) is soft through its penalties. In the business case a short-staffed shift costs
1,000 points per missing person, so the cost reads as roughly "people missing × 1,000 + everything else".

**Ontario rules (business case only).** From the Employment Standards Act guide on hours of work (a model, not legal
advice):

- **11 hours off between shifts.** With these shift times it forbids evening or night followed by a day shift, and a
  night followed by an evening. It is generated from the shift times into $R_t$.
- **At most 48 hours a week:** $\sum_{d \in w}\sum_t l_t x_{idt} \le 2{,}880$ minutes for each Monday-to-Sunday week.
- **Weekly rest:** 24 hours off in each week, or 48 hours off in each two-week block, checked exactly on a minute
  clock.

**Fairness.** Nights and weekend shifts are the unpopular ones. $u_i$ counts employee $i$'s unpopular shifts, scaled
to a full-time contract by $c_i$; the spread is $S = \max_i c_i u_i - \min_i c_i u_i$, in 0.01 shifts. At $\mu = 10$,
one shift of spread costs as much as one missing person.

### Baseline (current practice)

The supervisor's greedy rule: day by day, fill each shift with the free employee who has the fewest hours so far.
Hill climbing with restarts is the simple-search baseline, CP-SAT at the same time limit the solver baseline, and the
published optima the reference for every gap.

### Modelling choices

- The tabu search works on the model directly; CP-SAT solves it as written. Every roster from either is scored again
  by an independent Python checker, which reproduces all 50 published benchmark rosters exactly.
- Hard rules are never traded for cost in a reported result: only rosters with no rule broken count.
- 120 seconds per run, a budget a scheduler could spend on a four-week roster.

### Scope guard

Out of scope: other metaheuristics, parallel search inside one run (parallelism is only independent seeds),
multi-skill rostering, breaks inside shifts, demand forecasting, real-time rescheduling and a MIP comparison.

## 3. Approach and solver choice

Rostering rules interact along each employee's sequence of days (runs, rest, weekends). CP-SAT proves optimality on
small instances but its model grows with staff × days × shift types, and on the largest instances it finds nothing in
120 seconds. A local search touches only a few days of one or two employees per move, so its cost follows the move,
not the instance. CP-SAT stays in the repo as the yardstick.

- **Representation.** One string per employee over the shift types and "off", so rule (1) holds by construction and
  every other rule except cover stays inside one employee's string.
- **Fast move scoring.** The search minimises cost plus a penalty $\lambda_r$ times the amount each hard-rule family
  is broken. Each employee keeps running totals, so a move re-scores only the stretches it touches. A test checks the
  fast score against a full rescore on random moves.
- **Moves.**

  | Move | What it does |
  |---|---|
  | N1 change | One employee, one day: another shift, off, or on |
  | N2 swap | Two employees exchange one day |
  | N3 block swap | Two employees exchange 2 to 7 consecutive days |
  | N4 pair | An employee's shift moves to another day of the week, aimed at a short or over-full shift |
  | N5 re-plan | Clear one to three employees and re-plan each whole row by dynamic programming over days, with the shift-type limits priced by Lagrangian relaxation |
  | N6 ejection chain | A short shift is taken by one employee, who gives up another shift or a whole weekend, and so on along up to four people; used in the business case |

- **Tabu search.** Each iteration scores a candidate list (moves on days where cover is short, moves aimed at short
  shifts, random changes, and repair moves on employees who break a rule) and takes the best move that is not tabu.
  When a move changes an (employee, day) cell, putting the old value back is tabu for a short random number of
  iterations, unless the move gives a new best. v1.0 made the whole cell tabu instead, which blocked the aimed cover
  moves (they all work on the few cells of a short shift's day); section 5 shows the screen that replaced it.
- **Adaptive penalties.** Every 50 iterations each $\lambda_r$ goes up if its rule is broken and down if it
  holds, so the search can pass through rosters that break a rule to reach better legal ones.
- **Restarts.** After a stretch with no new best, restart from the best legal roster with a random kick.
- **Tuning.** Parameters were tuned on instances 1 to 6 only and then frozen for all 24.
- **CP-SAT yardstick.** The same model in OR-Tools CP-SAT 9.15, run two ways so the race is fair: 4 workers against
  the best of 4 tabu seeds side by side, and 1 worker against 1 tabu seed.
- **Quality.** 39 GoogleTest tests under AddressSanitizer and UndefinedBehaviorSanitizer with GCC and Clang, 39
  pytest tests, clang-format, ruff, a Google Benchmark of move scoring, and a CI job that checks the C++ scorer
  against the Python checker on all published rosters.

## 4. Results

### 4.1 The benchmark: 24 instances at 120 seconds

Tabu search ran 5 seeds per instance. The gap is to the proven optimum; a run counts only if its roster is legal. Full
per-instance tables are in [`results/m4.md`](results/m4.md).

Each instance's gap is its median run's; the table gives the mean and the median of those across the group.

| Instances | Size | Tabu: legal runs | Tabu: mean gap | Tabu: median gap | Hill climbing: legal runs | CP-SAT 4 workers: legal | CP-SAT: mean gap |
|---|---|---|---:|---:|---|---|---:|
| 1-12 | 8-60 staff, 2-4 weeks | 60/60 | 7.7% | 1.8% | 52/60 | 12/12 | 15.7% |
| 13-19 | 20-120 staff, 4-12 weeks | 35/35 | 48.0% | 17.2% | 2/35 | 7/7 | 117.0% |
| 20-24 | 50-150 staff, 26-52 weeks | 20/25 | 129.8% | 119.9% | 0/25 | 0/5 | none legal |

The 20-24 mean rose from v1.0's 108.3% only because instance 24 now has a legal median run (252.9%); on 20, 21 and
23, which had one in both versions, every median gap fell (30.0% to 26.4%, 45.2% to 33.3%, 249.6% to 206.4%).

The greedy rule broke at least one rule on all 24 instances.

- **Against CP-SAT on 4 cores** (best of 4 tabu seeds): tabu better on 18, tied on 4, worse on 2.
- **Against CP-SAT on 1 core** (one seed each): tabu better on 22, tied on 2, worse on 0.
- **Against hill climbing:** the median tabu run is better on 9 of the 10 instances where hill climbing finds a legal
  roster.
- **Against v1.0** (the cell-based tabu memory): of the 22 instances with a legal median run in both, the median run
  improved on 15, tied on 1 and got worse on 6. The large losses are instance 5 (1.4% to 8.7%) and instance 14
  (12.5% to 16.0%); the big wins are instance 8 (68.6% to 52.3%), 13 (227.5% to 188.8%) and 21 (45.2% to 33.3%).

### 4.2 The business case: a 40-person fulfilment centre

120 seconds per run, tabu search the median of 5 seeds, no fairness term. Full tables are in
[`results/m5.md`](results/m5.md).

| Method | Legal | Required shifts unfilled (of 660) | Requests broken | Unpopular-shift spread | Overtime to fill the gaps |
|---|---|---:|---:|---:|---:|
| Greedy (supervisor's rule) | no, 19 rule breaks | 40 | 28 | 10 | $10,560 |
| **Tabu search** | yes, 5/5 | **1** | 16 | 15 | **$264** |
| Tabu search without ejection chains | yes, 5/5 | 1 | 17 | 15 | $264 |
| CP-SAT, 4 workers, median of 5 seeds | yes, 5/5 | 5 | 12 | 16 | $1,320 |

**In dollars.** Each unfilled 8-hour shift has to be covered by someone on overtime. At an assumed $22 an hour and
time and a half, that is $264 a shift. Against the supervisor's rule the search saves about **$10,300 of overtime per
four-week roster, about $134,000 a year** over 13 rosters, and its roster keeps every labour rule, where the
spreadsheet roster breaks 19 and could not be posted as it stands. The wage is an assumption, not data; the saving
scales with it.

- The ejection chain was added after the first runs showed every employee near an open shift sitting at a limit
  (minutes, two weekends, rest). In v1.0 it cut the median from 2 unfilled shifts to 1. With the v1.1 tabu memory
  the search without chains also reaches 1, so the chain now only trims the cost (median 1,260 against 1,320 points).
- CP-SAT is erratic on this instance: its five seeds left 3, 6, 3, 5 and 8 shifts unfilled, against a lower bound of
  110 points (no shift unfilled). The tabu search left 0 to 2 in every run without the fairness term, and its best
  roster has none unfilled (cost 370).

## 5. Sensitivity and scenario analysis

**Time.** On the large instances the tabu search keeps improving with time and CP-SAT does not catch up. On instance
20 the median gap goes from 72.5% at 30 s to 26.4% at 120 s and 18.9% at 600 s; CP-SAT has no legal roster until
600 s, where it reaches 188.7%. On instance 24 (150 staff, a year) the search goes from 252.9% at 120 s to 193.2% at
600 s, while CP-SAT ran out of memory at 600 s even with a 4 GB cap.

![Gap to the optimum against time on instances 20, 22 and 24](results/time_curve.svg)

**Which parts matter.** Switching one part off at a time on instances 7 to 15 (3 seeds each, 120 s):

| Search | Mean gap | Change |
|---|---:|---:|
| Full search | 37.7% | |
| No cover moves (N4) | 69.7% | +32.1 points |
| Fixed penalties | 46.9% | +9.2 points |
| No re-planning (N5) | 38.6% | +0.9 points |
| No block swaps (N3) | 35.3% | -2.4 points |
| No tabu memory | 32.2% | -5.4 points |
| No restarts | 31.2% | -6.5 points |

The aimed cover moves and the adaptive penalties earn the result. The tabu memory and the restarts still do not: the
search does better without them on these instances, and that is reported rather than tuned away.

**The tabu memory.** In v1.0 the same ablation put the search 11.8 points better with no memory at all. The memory
then made a whole (employee, day) cell tabu after any change, and the aimed cover moves all work on the few cells of a
short shift's day, so the memory blocked the moves that matter most. v1.1 forbids only putting the old value back.
A screen on instances 1 to 15 (3 seeds, 120 s, [`results/screen/`](results/screen/screen_runs.csv)) compared four
memories; each figure is the instance's median run:

| Instance | v1.0 cell rule | No memory | Value rule, v1.0 tenure | **Value rule, short tenure** |
|---|---:|---:|---:|---:|
| 5 | 1.4% | 8.3% | 0.9% | 1.6% |
| 8 | 68.9% | 39.2% | 55.3% | 52.9% |
| 9 | 17.3% | 9.8% | 14.6% | 12.5% |
| 12 | 8.8% | 8.2% | 6.3% | 5.9% |
| 13 | 227.9% | 162.9% | 198.1% | 188.8% |
| 15 | 51.3% | 45.3% | 56.7% | 48.6% |
| Better than the cell rule on | | 11 of 15 | 7 of 15 | 11 of 15 |

The short-tenure value rule is the new default (tenure 2 + 5% to 15% of the staff, in iterations). No memory still
wins on the hardest instances (8, 9, 13 and 15) but loses badly on instance 5, so the memory stays, smaller. The
default was picked on instances 1 to 15, so only 16 to 24 are untouched by that choice.

![Ablation: change in mean gap when one part is switched off](results/ablation.svg)

**The price of fairness.** Sweeping the fairness weight on the fulfilment centre (tabu search, median of 5 seeds):

| Weight $\mu$ | Unpopular-shift spread | Required shifts unfilled | Requests broken |
|---:|---:|---:|---:|
| 0 | 15 | 1 | 16 |
| 1 | 11 | 1 | 14 |
| 5 | 8 | 2 | 17 |
| 10 | 8 | 2 | 18 |

A small weight is free: at $\mu = 1$ the spread drops by four shifts with no extra unfilled shift and fewer broken
requests. Halving the spread (15 to 8 shifts) costs one unfilled shift ($264 of overtime a roster), and pushing harder
buys nothing more.

![Cost against unpopular-shift spread for each fairness weight](results/fairness.svg)

**What each Ontario rule costs.** Taking one rule out at a time. Neither cheapest roster is proven, so each price is
a range between the best rosters found and CP-SAT's lower bounds:

- **11 hours off between shifts** is the one that bites. Without it every tabu run fills every shift, and three of
  them reach CP-SAT's lower bound of 100, so that roster is optimal. The rule costs 10 to 270 points: under one
  unfilled shift, and the only rule whose price is proven above zero.
- **48 hours a week** and **weekly rest** cost 0 to 260 points: their lower bounds are no better than with every rule
  in, and the search still leaves a shift unfilled in some runs without them.

## 6. Limitations and next steps

- The mean gap on instances 1 to 12 is 7.7%, against a 5% target (v1.0's README called its 8.9% a median; it was the
  mean). Instance 8 (52.3%) and instance 9 (12.8%) carry most of it; the median instance is at 1.8%.
- The tabu search never finds a legal roster on instance 22, and its gaps on instances 23 and 24 are above 190%.
- The tabu memory and the restarts still hurt at 120 s on instances 7 to 15 (5.4 and 6.5 points). The value rule
  halved the memory's cost but did not make it pay; the search works more as an aimed local search with adaptive
  penalties than as a classic tabu search. Dropping the memory on large instances only, or longer stall limits, are
  the next experiments.
- CP-SAT now runs 5 seeds on the fulfilment centre without the fairness term, but once per setting elsewhere and once
  per benchmark instance.
- The fulfilment centre is synthetic and the Ontario rules are a model, not legal advice. The labour-rule prices are
  wide ranges because neither side of each comparison is proven.
- The repo name still says CP-SAT, the yardstick, rather than the method.
- The overtime figure rests on an assumed wage and treats every unfilled shift as covered by overtime.
- Next steps: decide the tabu memory by instance size, add CP-SAT seeds on the benchmark, and test the search on the
  INRC-II competition instances.

## 7. How to run

```bash
git clone https://github.com/arshdeepdandiala/shift-scheduling-cpsat
cd shift-scheduling-cpsat

# C++ search (CMake 3.24+, Ninja, a C++20 compiler)
cmake --preset dev && cmake --build --preset dev && ctest --preset dev     # Debug + sanitizers
cmake --preset release && cmake --build --preset release                   # optimised build

# Python checker, CP-SAT yardstick and experiment scripts
pip install -e ".[dev]" && pytest -q

# The fulfilment centre: solve, then score with the independent checker
build/release/roster solve data/warehouse.txt --method tabu --chains --time 30 --out warehouse.xml
shiftsched check --instance data/warehouse.txt --roster warehouse.xml
shiftsched cpsat --instance data/warehouse.txt --time 30

# Benchmark files (not committed), then the experiments
python data/get_curtois.py
python scripts/run_benchmark.py --methods tabu,hill,greedy,cpsat --instances 1-24 --time 120 --seeds 5 --out runs.csv
python scripts/business_case.py run --time 120 --seeds 5 --out m5_runs.csv
python scripts/business_case.py report --runs m5_runs.csv --out m5.md
```

`roster solve` methods: `greedy`, `hill` and `tabu` (the default), with `--time`, `--seed`, `--fairness MU`,
`--chains`, and switches such as `--no-blocks` or `--no-restarts` for the ablation. The published results come from
the GitHub Actions workflows in `.github/workflows/` (`experiments.yml` for the benchmark, `business-case.yml` for the
fulfilment centre), which commit their tables back to the branch they run on (a `bench/` branch on push, or any
branch but main when run by hand). `tabu-memory-screen.yml` reruns the memory screen. GoogleTest and Google Benchmark are
fetched by CMake.

## Related projects

Sister repos: [vehicle-routing-alns](https://github.com/arshdeepdandiala/vehicle-routing-alns),
[demand-forecast-replenishment](https://github.com/arshdeepdandiala/demand-forecast-replenishment),
[inventory-optimization](https://github.com/arshdeepdandiala/inventory-optimization),
[supplier-allocation-milp](https://github.com/arshdeepdandiala/supplier-allocation-milp),
[capacitated-lot-sizing](https://github.com/arshdeepdandiala/capacitated-lot-sizing). Portfolio and case studies:
[arshdeepsingh.ca](https://arshdeepsingh.ca).

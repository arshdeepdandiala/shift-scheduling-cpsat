# shift-scheduling-cpsat

[![CI](https://github.com/arshdeepdandiala/shift-scheduling-cpsat/actions/workflows/ci.yml/badge.svg)](https://github.com/arshdeepdandiala/shift-scheduling-cpsat/actions/workflows/ci.yml)
[![C++20](https://img.shields.io/badge/C%2B%2B-20-blue.svg)](https://en.cppreference.com/w/cpp/20)
[![Python 3.11+](https://img.shields.io/badge/python-3.11%2B-blue.svg)](https://www.python.org/)
[![License: MIT](https://img.shields.io/badge/License-MIT-yellow.svg)](LICENSE)

Build four-week staff rosters that keep every labour rule, fill as many required shifts as possible and meet staff
requests, with a tabu search written from scratch in C++20. The project measures how close that search gets to the
proven optima of a public rostering benchmark, how it compares with Google OR-Tools CP-SAT on the same cores and time,
and what Ontario's labour rules and a fair share of nights and weekends cost a 40-person fulfilment centre.

> **Result (v1.0):** in 120 seconds per instance the search finds a legal roster on **23 of the 24** Curtois and Qu
> benchmark instances, where CP-SAT on the same 4 cores finds one on 19. Against CP-SAT it is better on **17**
> instances, tied on 3 and worse on 4. On a synthetic 40-person fulfilment centre under Ontario rules it leaves a
> median of **1 of 660** required shifts unfilled, where the supervisor's greedy rule leaves 40 and breaks 19 rules.
> Its median gap to the optimum on the 12 smaller instances is 8.9%, short of the 5% target.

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
  Recently changed (employee, day) cells are tabu for a random number of iterations, unless the move gives a new best.
- **Adaptive penalties.** Every 50 iterations each $\lambda_r$ goes up if its rule is broken and down if it
  holds, so the search can pass through rosters that break a rule to reach better legal ones.
- **Restarts.** After a stretch with no new best, restart from the best legal roster with a random kick.
- **Tuning.** Parameters were tuned on instances 1 to 6 only and then frozen for all 24.
- **CP-SAT yardstick.** The same model in OR-Tools CP-SAT 9.15, run two ways so the race is fair: 4 workers against
  the best of 4 tabu seeds side by side, and 1 worker against 1 tabu seed.
- **Quality.** 31 GoogleTest tests under AddressSanitizer and UndefinedBehaviorSanitizer with GCC and Clang, 39
  pytest tests, clang-format, ruff, a Google Benchmark of move scoring, and a CI job that checks the C++ scorer
  against the Python checker on all published rosters.

## 4. Results

### 4.1 The benchmark: 24 instances at 120 seconds

Tabu search ran 5 seeds per instance. The gap is to the proven optimum; a run counts only if its roster is legal. Full
per-instance tables are in [`results/m4.md`](results/m4.md).

| Instances | Size | Tabu: legal runs | Tabu: median gap | Hill climbing: legal runs | CP-SAT 4 workers: legal | CP-SAT: mean gap |
|---|---|---|---:|---|---|---:|
| 1-12 | 8-60 staff, 2-4 weeks | 60/60 | 8.9% | 55/60 | 12/12 | 11.4% |
| 13-19 | 20-120 staff, 4-12 weeks | 35/35 | 52.4% | 2/35 | 7/7 | 117.3% |
| 20-24 | 50-150 staff, 26-52 weeks | 16/25 | 108.3% | 0/25 | 0/5 | none legal |

The greedy rule broke at least one rule on all 24 instances.

- **Against CP-SAT on 4 cores** (best of 4 tabu seeds): tabu better on 17, tied on 3, worse on 4. CP-SAT wins on
  instances 2, 3, 8 and 9, where it is close to the optimum.
- **Against CP-SAT on 1 core** (one seed each): tabu better on 20, tied on 3, worse on 1.
- **Against hill climbing:** the median tabu run is better on 10 of the 11 instances where hill climbing finds a legal
  roster.

### 4.2 The business case: a 40-person fulfilment centre

120 seconds per run, tabu search the median of 5 seeds, no fairness term. Full tables are in
[`results/m5.md`](results/m5.md).

| Method | Legal | Required shifts unfilled (of 660) | Requests broken | Unpopular-shift spread |
|---|---|---:|---:|---:|
| Greedy (supervisor's rule) | no, 19 rule breaks | 40 | 28 | 10 |
| **Tabu search** | yes, 5/5 | **1** | 22 | 15 |
| Tabu search without ejection chains | yes, 5/5 | 2 | 17 | 13 |
| CP-SAT, 4 workers | yes | 5 | 8 | 16 |

- The ejection chain was added after the first runs showed every employee near an open shift sitting at a limit
  (minutes, two weekends, rest). It cuts the median from 2 unfilled shifts to 1.
- CP-SAT is erratic on this instance. In this run it left 5 shifts unfilled; in the previous one it found a roster
  with none unfilled (cost 150, against a lower bound of 110). Without the fairness term the tabu search leaves 1 or 2
  in every run, and one of its 50 runs on the centre found a roster with none unfilled.

## 5. Sensitivity and scenario analysis

**Time.** On the large instances the tabu search keeps improving with time and CP-SAT does not catch up. On instance
20 the median gap goes from 94.9% at 30 s to 30.0% at 120 s and 22.6% at 600 s; CP-SAT has no legal roster until
600 s, where it reaches 188.7%. On instance 24 (150 staff, a year) CP-SAT ran out of memory at 600 s even with a 4 GB
cap.

![Gap to the optimum against time on instances 20, 22 and 24](results/time_curve.svg)

**Which parts matter.** Switching one part off at a time on instances 7 to 15 (3 seeds each, 120 s):

| Search | Mean gap | Change |
|---|---:|---:|
| Full search | 43.5% | |
| No cover moves (N4) | 94.5% | +51.0 points |
| Fixed penalties | 51.7% | +8.2 points |
| No re-planning (N5) | 46.5% | +3.0 points |
| No block swaps (N3) | 40.7% | -2.8 points |
| No restarts | 39.3% | -4.1 points |
| No tabu memory | 31.6% | -11.8 points |

The aimed cover moves and the adaptive penalties earn the result. The tabu memory and the restarts do not: on these
instances the search does better without them, and that is reported rather than tuned away (section 6).

![Ablation: change in mean gap when one part is switched off](results/ablation.svg)

**The price of fairness.** Sweeping the fairness weight on the fulfilment centre (tabu search, median of 5 seeds):

| Weight $\mu$ | Unpopular-shift spread | Required shifts unfilled | Requests broken |
|---:|---:|---:|---:|
| 0 | 15 | 1 | 22 |
| 1 | 13 | 1 | 15 |
| 5 | 8 | 2 | 17 |
| 10 | 8 | 3 | 16 |

A small weight is free: at $\mu = 1$ the spread drops by two shifts with no extra unfilled shift. Halving the spread
(15 to 8 shifts) costs about one unfilled shift, and pushing harder buys nothing more.

![Cost against unpopular-shift spread for each fairness weight](results/fairness.svg)

**What each Ontario rule costs.** Taking one rule out at a time. Neither cheapest roster is proven, so each price is
a range between the best rosters found and CP-SAT's lower bounds:

- **11 hours off between shifts** is the one that bites. Without it CP-SAT proves the optimum (cost 100) and every
  tabu run fills every shift. Taking both full runs together, the rule costs 10 to 50 points: well under one
  unfilled shift.
- **48 hours a week** and **weekly rest** cost nothing measurable: the search does no better without them.

## 6. Limitations and next steps

- The median gap on instances 1 to 12 is 8.9%, against a 5% target. Instance 8 (68.6%) and instance 9 (15.9%) carry
  most of it.
- The tabu search never finds a legal roster on instance 22, and its gaps on instances 13, 23 and 24 are above 200%.
- The ablation shows the tabu memory and restarts hurt at 120 s on instances 7 to 15. The search works more as an
  aimed local search with adaptive penalties than as a classic tabu search. A retune of the tabu tenure, or dropping
  it, is the obvious next experiment.
- CP-SAT ran once per setting, and its results on the fulfilment centre swing from run to run. A fair verdict needs
  several CP-SAT seeds.
- The fulfilment centre is synthetic and the Ontario rules are a model, not legal advice. The labour-rule prices are
  wide ranges because neither side of each comparison is proven.
- The repo name still says CP-SAT, the yardstick, rather than the method.
- Next steps: retune or remove the tabu tenure, add CP-SAT seeds, and test the search on the INRC-II competition
  instances.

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
fulfilment centre), which commit their tables back to the branch they run on. GoogleTest and Google Benchmark are
fetched by CMake.

## Related projects

Sister repos: [vehicle-routing-alns](https://github.com/arshdeepdandiala/vehicle-routing-alns),
[demand-forecast-replenishment](https://github.com/arshdeepdandiala/demand-forecast-replenishment),
[inventory-optimization](https://github.com/arshdeepdandiala/inventory-optimization),
[supplier-allocation-milp](https://github.com/arshdeepdandiala/supplier-allocation-milp),
[capacitated-lot-sizing](https://github.com/arshdeepdandiala/capacitated-lot-sizing). Portfolio and case studies:
[arshdeepsingh.ca](https://arshdeepsingh.ca).

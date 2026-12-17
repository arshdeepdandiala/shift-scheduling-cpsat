# v1 plan: shift scheduling with CP-SAT

Status: plan for review. Nothing is built yet.

This is breadth repo 2 of 3. The core repos model planning problems as MILPs, and the vehicle routing repo writes its
own search in C++. This repo shows the third tool in the OR kit: **constraint programming**. Rostering is where CP
earns its place, because the hard part is not the cost but the rules (rest between shifts, runs of days, weekends
off), and CP states those rules directly. The question it answers is: **how close does an off-the-shelf CP solver get
to the proven optimum on a public rostering benchmark in a few minutes, how much better is that than the greedy rule
a scheduler would use, and what does a fair roster cost?**

## 1. Business problem

A fulfilment centre runs three 8-hour shifts a day, seven days a week, with about 40 staff on full-time and part-time
contracts. Each shift needs a target number of people, which follows the order profile of the week. Staff have days
they cannot work and shifts they would like or would rather avoid. Today a supervisor builds the four-week roster in
a spreadsheet: fill each shift with whoever is free and has the fewest hours so far, then patch the gaps.

**Question:** who works which shift on which day, so that every labour rule holds, cover is as close to target as
possible and staff requests are met where they can be? How many under-staffed shifts and broken requests does a
solver remove compared with the spreadsheet rule, and how much does it cost to also share nights and weekends evenly?

Two data sources, both public or generated:

- **Benchmark:** the 24 staff scheduling instances of Curtois and Qu (2014), from schedulingbenchmarks.org. They range
  from 8 staff over 2 weeks to 150 staff over 52 weeks, with 1 to 32 shift types. The site publishes the best known
  solution and lower bound for each; instances 1 to 23 are proven optimal and instance 24 is within 1 of its bound.
  That gives an honest gap for every result. The files are downloaded by a script with checksums and are not
  committed, because the site states no licence for redistribution. The download, the checker tests against the
  published rosters and the benchmark runs happen in GitHub Actions (section 3).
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

Constraints (1) to (9) are hard and (10) is soft through the penalties. In CP-SAT, (5) to (7) are written as
forbidden sequences on each employee's work/off string, following the format guide's rules at the horizon ends. The
variable names carry into the code: `Instance.cover` is $u$, `Roster.x` is $x$.

### 2.4 Business case additions

**Ontario labour rules** (Employment Standards Act, hours of work; the guide notes industry exemptions, and this is a
model, not legal advice):

- At most 8 hours a day and 48 hours a week. Shifts are 8 hours, so the daily limit holds by construction and the
  weekly limit is a sum over each Monday–Sunday week.
- 11 consecutive hours off each day. Modelled as at least 11 hours between the end of one shift and the start of the
  next, which also covers the 8-hours-between-shifts rule. With shifts 07–15, 15–23 and 23–07, this forbids
  evening→day and night→day or evening on the next day; $R_t$ is generated from shift times, not typed in.
- 24 consecutive hours off in each work week, **or** 48 consecutive hours off in every two consecutive weeks. The
  "or" is a Boolean per two-week block, which CP-SAT handles directly.

**Fairness.** Nights and weekend shifts are the unpopular ones. For each employee, count them per contracted hour.
Fairness is the spread (largest minus smallest) of that count across employees. The fair roster minimises the spread
subject to cost $\le (1+\varepsilon)\,C^\*$, where $C^\*$ is the best cost found without fairness. Sweeping
$\varepsilon \in \{0, 1\%, 2\%, 5\%, 10\%\}$ gives the price of fairness curve.

## 3. Approach and why

### Solver: OR-Tools CP-SAT

CP-SAT combines constraint propagation, clause learning and a MIP-style linear relaxation, and runs a portfolio of
strategies in parallel. It handles sequence rules, Booleans and "or" constraints without big-M tricks, and it reports
a lower bound, so every run has a proven gap. It is free, which matters for a public repo. OR-Tools is pinned
(9.15.6755, as in the vehicle routing repo).

Search set-up: one worker per core of the runner (4 on a standard GitHub runner), solution hint from the greedy
roster, a fixed random seed. Parallel runs can vary, so the experiments record the bound and gap of each run, and
repeat the key table with 3 seeds.

### Language: Python

CP-SAT's main interface is Python, and the vehicle routing repo already shows C++. Package layout, typed, tested with
pytest, linted with ruff.

### Independent checker

A roster checker, written separately from the model, reads any roster, checks every hard rule and computes the
objective. Every result in the repo, from every method, is scored by the checker, not by the solver. The checker is
validated against the 24 published best-known rosters: it must reproduce each published value exactly.

### Where the benchmark runs

The benchmark site cannot be reached from the environment that writes this code, so the data never passes through
it. Two GitHub Actions workflows do the work in the open:

- **CI** (every push and pull request): ruff, unit tests on small hand-built instances, then a job that downloads the
  24 instances and published rosters (cached, checksums verified) and runs the checker and model tests on them.
- **Benchmark** (runs when a branch named `bench/...` is pushed): downloads the data, runs the experiment script and
  commits the result tables and charts back to that branch. The branch then goes up as a normal pull request, so
  every reported number comes from a public, logged run.

### Baselines and comparison

| Method | Role |
| --- | --- |
| Greedy fill (supervisor's spreadsheet rule) | "Before": day by day, fill each shift with the free employee who has the fewest hours so far, respecting the hard rules |
| Greedy + local search | Greedy start improved by moving and swapping single shifts, same time budget as CP-SAT |
| **CP-SAT (this repo)** | The model, at 120 s |
| Published best known (Curtois and Qu, schedulingbenchmarks.org) | Proven optimum for instances 1–23, the gap reference |

The published Gurobi and branch-and-price results in Curtois and Qu (2014) are quoted for context only: different
hardware, one thread, one-hour limit, so not a like-for-like race.

## 4. Milestones

| Milestone | Delivers | Done when |
| --- | --- | --- |
| **M1 core** | Package, instance parser (text format), roster checker, download script with checksums, pytest, CI with the data job | Checker scores all 24 published best-known rosters at exactly their published values; hand-built small cases test each rule |
| **M2 model + baselines** | CP-SAT model, greedy fill, greedy + local search, CLI `shiftsched solve` | CP-SAT proves the optimum on instance 1 (607); every roster from every method passes the checker on instances 1–12 |
| **M3 benchmark experiments** | Benchmark workflow; all 24 instances: CP-SAT at 120 s, greedy and greedy + LS; gap to best known; time curve (30 / 120 / 600 s) on three large instances; 3 seeds on instances 1–12 | Results table and 2 charts in `results/`, committed by the workflow; main run under 1 hour of wall time, split across parallel jobs |
| **M4 business case** | Warehouse generator, Ontario rules, fairness objective, price of fairness sweep, cost of each labour rule (switch one off at a time) | Table and chart: under-staffed shifts and broken requests, greedy vs CP-SAT; spread vs cost for each $\varepsilon$ |
| **M5 ship** | README in the portfolio layout, v1.0.0 release notes, career kit and website card | CI green, release notes |

## 5. Targets

- Checker: exact match on all 24 published rosters (this is a hard gate before any result is reported).
- CP-SAT at 120 s: a roster for every instance it can load; proven optimal on most of instances 1–12; average gap to
  the best known within 5% on instances 1–19. Results on 20–24 (26 and 52 weeks) are reported as they come, with the
  bound.
- Against greedy + local search at the same time: lower cost on every instance where both find a roster. Where the
  heuristic wins or CP-SAT finds nothing, that is reported.
- Business case: under-staffed shifts and broken requests removed against the spreadsheet rule, and the extra cost of
  a fair roster at each $\varepsilon$, in plain numbers.

## 6. Out of scope (scope guard)

- Multi-skill and multi-activity rostering, breaks inside shifts, demand forecasting, real-time rescheduling.
- A MIP comparison (HiGHS on the same model). The network design repo covers MIP decomposition; one table here is a
  stretch item only if M4 finishes early.
- INRC-I and INRC-II competition instances.
- A web app or roster UI. Rosters are shown as a heat-map chart in the README.

## 7. Repo structure

```
shift-scheduling-cpsat/
  pyproject.toml, README.md, LICENSE
  src/shiftsched/     instance.py, roster.py, checker.py, model.py, greedy.py, local_search.py,
                      fairness.py, warehouse.py, cli.py
  data/               get_curtois.py (downloads, checks SHA-256), checksums.txt, best_known.csv, make_warehouse.py
  tests/              pytest
  scripts/            run_benchmark.py, run_business_case.py, plots.py
  results/            tables and figures
  .github/workflows/ci.yml, benchmark.yml
```

## 8. Open decisions for review

1. **Repo name:** `shift-scheduling-cpsat` (recommended: problem plus method, like the others).
2. **Business case:** a synthetic fulfilment centre with Ontario rules (recommended: it fits a supply chain profile and
   lets the labour rules be real ones), or a hospital ward built from a benchmark instance.
3. **Data access:** decided Dec 17 2026: GitHub Actions downloads the data and runs the benchmark (section 3).

## References

- Curtois, T. and Qu, R. (2014). Computational results on new staff scheduling benchmark instances. Technical report,
  ASAP Research Group, School of Computer Science, University of Nottingham.
- Burke, E. K. and Curtois, T. (2014). New approaches to nurse rostering benchmark instances. *European Journal of
  Operational Research* 237(1), 71–81.
- Ontario Ministry of Labour, Immigration, Training and Skills Development. Your guide to the Employment Standards
  Act: hours of work.
- Perron, L. and Didier, F. CP-SAT, Google OR-Tools.

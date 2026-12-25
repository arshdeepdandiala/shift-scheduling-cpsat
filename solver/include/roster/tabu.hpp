// The main method: tabu search with adaptive rule penalties, restarts and ruin-and-recreate (docs/plan.md
// section 3.2).
//
// Each iteration scores a candidate list of moves and makes the best one that is not tabu:
//   - N1 change on random cells, biased to days where cover is short,
//   - N2 swap of two employees on one of a few focus days,
//   - N3 block swap of two employees over 2 to 7 days starting on a focus day,
//   - N4 pair: one employee's shift moved to another day within a week, to fill a short shift or empty a full one,
//   - repair moves (N1, N4 or N2) on employees who break a rule, while the roster is not legal.
// Tabu memory, theta iterations drawn at random from a range that grows with the number of employees. With the default
// value attribute, a move is tabu if it puts back a value that an (employee, day) cell held before a recent change:
// the move is not undone, but the cell can still take any other value. With the cell attribute (the original rule),
// a move is tabu if it touches any recently changed cell at all. A tabu move is allowed if it gives a new best legal
// roster.
// Every K iterations each rule's penalty weight is multiplied by (1 + delta) if the rule is broken and divided by it
// if not (strategic oscillation). After L iterations without a new best, the search restarts from the best roster with
// a kick of random block swaps.
// Between iterations, N5 ruin and recreate takes a set share of the work: it clears one to replan_staff employees and
// re-plans each whole row by dynamic programming (replan.hpp), keeping the result if it lowers the penalised score.
// With chains on, every chain_period iterations N6 tries an ejection chain on a shift that is short of people: one
// employee takes the shift and gives up another shift (or another weekend), the next takes what was given up, and so
// on, up to chain_depth employees. The chain is kept only if it lowers the penalised score.
#pragma once

#include <cstdint>
#include <vector>

#include "roster/hill_climb.hpp"
#include "roster/instance.hpp"
#include "roster/roster.hpp"
#include "roster/scorer.hpp"

namespace roster {

struct TabuOptions {
    SearchOptions base;    // time limit, move limit, seed, starting weights, kick size
    int candidates = 150;  // moves scored per iteration
    int focus_days = 3;    // days the swaps are drawn from in one iteration
    // Share of each kind in the candidate list; block swaps take the rest. Repair moves replace that share of the
    // list while the roster breaks a rule.
    double share_change = 0.25;
    double share_pair = 0.25;
    double share_swap = 0.30;
    double share_repair = 0.30;
    double share_fair = 0.10;  // business case: share of candidates that move unpopular shifts from top to bottom
    // theta range as a share of the number of employees, plus tenure_add. v1.0 used 0.15, 0.40 and 3 with the cell
    // rule; the short tenure with the value rule won the screen on instances 1-15 (results/screen/).
    double tenure_min = 0.05;
    double tenure_max = 0.15;
    int tenure_add = 2;
    // What the memory forbids: kValue forbids putting a recently replaced value back in its cell, kCell forbids
    // touching a recently changed cell. kCell blocks the aimed cover moves, which all work on the few cells of a short
    // shift's day; the ablation of v1.0 found the search better with no memory at all than with kCell.
    enum class Attribute { kValue, kCell };
    Attribute tabu_attribute = Attribute::kValue;
    int penalty_period = 50;      // K
    double penalty_step = 0.15;   // delta
    double penalty_floor = 0.01;  // a weight stays within [floor, ceiling] times its starting value
    double penalty_ceiling = 100.0;
    std::int64_t stall_limit = 4000;  // L: iterations without a new best before a restart
    double replan_share = 0.5;        // share of the work spent on ruin and recreate (N5), roughly a share of the time
    int replan_staff = 3;             // at most this many employees cleared and re-planned at once
    int chain_depth = 4;              // N6: at most this many employees in one ejection chain
    int chain_period = 100;           // N6: iterations between ejection chains
    int chain_polish = 3;             // N6: passes of chains over the best roster's short shifts before a restart
    // Switches for the ablation study.
    bool block_moves = true;
    bool pair_moves = true;
    bool replans = true;
    bool adaptive_penalties = true;
    bool restarts = true;
    bool fairness_guide = false;  // add Delta::guide to each move's value (business case only)
    bool fairness_moves = true;   // draw share_fair of the candidates with fair_move() (business case only)
    bool chains = false;          // N6 ejection chains (off by default: measured on the business case, docs/plan.md)
};

struct HistoryPoint {
    double seconds;
    std::int64_t iteration;
    std::int64_t cost;
};

struct TabuResult : SearchResult {
    std::int64_t iterations = 0;
    std::int64_t replans = 0;  // re-plans that were made (improved the penalised score)
    std::int64_t chains = 0;   // ejection chains that were kept
    double seconds_to_best = 0.0;
    std::vector<HistoryPoint> history;  // each new best legal roster
};

TabuResult tabu_search(const Instance& inst, const Roster& start, const TabuOptions& opt);

}  // namespace roster

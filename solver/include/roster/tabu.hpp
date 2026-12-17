// The main method: tabu search with adaptive rule penalties and restarts (docs/plan.md section 3.2).
//
// Each iteration scores a candidate list of moves and makes the best one that is not tabu:
//   - N1 change on random cells, biased to days where cover is short,
//   - N2 swap of two employees on one of a few focus days,
//   - N3 block swap of two employees over 2 to 7 days starting on a focus day.
// A move is tabu if it changes an (employee, day) cell changed in the last theta iterations, theta drawn at random
// from a range that grows with the number of employees. A tabu move is allowed if it gives a new best legal roster.
// Every K iterations each rule's penalty weight is multiplied by (1 + delta) if the rule is broken and divided by it
// if not (strategic oscillation). After L iterations without a new best, the search restarts from the best roster with
// a kick of random block swaps.
#pragma once

#include <cstdint>
#include <vector>

#include "roster/hill_climb.hpp"
#include "roster/instance.hpp"
#include "roster/roster.hpp"
#include "roster/scorer.hpp"

namespace roster {

struct TabuOptions {
    SearchOptions base;        // time limit, move limit, seed, starting weights, kick size
    int candidates = 400;      // moves scored per iteration
    int focus_days = 3;        // days the swaps are drawn from in one iteration
    double tenure_min = 0.15;  // theta range as a share of the number of employees, plus tenure_add
    double tenure_max = 0.40;
    int tenure_add = 3;
    int penalty_period = 50;      // K
    double penalty_step = 0.15;   // delta
    double penalty_floor = 0.01;  // a weight stays within [floor, ceiling] times its starting value
    double penalty_ceiling = 100.0;
    std::int64_t stall_limit = 4000;  // L: iterations without a new best before a restart
    // Switches for the ablation study.
    bool block_moves = true;
    bool adaptive_penalties = true;
    bool restarts = true;
};

struct HistoryPoint {
    double seconds;
    std::int64_t iteration;
    std::int64_t cost;
};

struct TabuResult : SearchResult {
    std::int64_t iterations = 0;
    double seconds_to_best = 0.0;
    std::vector<HistoryPoint> history;  // each new best legal roster
};

TabuResult tabu_search(const Instance& inst, const Roster& start, const TabuOptions& opt);

}  // namespace roster

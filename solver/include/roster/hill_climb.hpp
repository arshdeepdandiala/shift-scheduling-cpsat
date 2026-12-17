// Baseline 2: hill climbing with restarts.
//
// From the start roster, scan change (N1) and swap (N2) moves in a random order and make the first one that lowers
// cost + sum_r weight[r] * violation[r]. When a full scan finds none, the roster is a local optimum: keep it if it is
// the best so far, then restart from the best roster after a random kick of block swaps. Stops at the time or
// iteration limit. The weights are fixed, unlike the tabu search's adaptive ones.
#pragma once

#include <cstdint>

#include "roster/instance.hpp"
#include "roster/roster.hpp"
#include "roster/scorer.hpp"

namespace roster {

struct SearchOptions {
    double time_limit = 10.0;     // seconds
    std::int64_t max_moves = -1;  // moves made, -1 for no limit (used by tests for repeatable runs)
    std::uint64_t seed = 1;
    Weights weights = default_weights();
    int kick_size = 0;  // block swaps per restart kick; 0 means max(3, staff / 10)
};

struct SearchResult {
    Roster roster;           // best legal roster found, or the least broken one if none is legal
    Breakdown breakdown;     // scored from scratch by evaluate()
    std::int64_t moves = 0;  // moves made
    std::int64_t evaluations = 0;
    int restarts = 0;
    double seconds = 0.0;
};

SearchResult hill_climb(const Instance& inst, const Roster& start, const SearchOptions& opt);

}  // namespace roster

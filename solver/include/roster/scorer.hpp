// Scoring a roster: the benchmark cost and, per hard-rule family, how much the rule is broken.
//
// evaluate() scores a whole roster from scratch, following the same rules as the Python checker
// (src/shiftsched/checker.py). Evaluator keeps running totals and scores a move by looking only at the days and runs it
// touches, which is what the search calls millions of times. Tests check that the two always agree.
#pragma once

#include <array>
#include <cstdint>
#include <string>
#include <vector>

#include "roster/instance.hpp"
#include "roster/roster.hpp"

namespace roster {

// Hard-rule families, numbered as in docs/plan.md section 2.3.
enum Rule : int {
    kRest,        // (2) a shift that cannot follow the one the day before
    kMaxShifts,   // (3) shifts of one type over the limit
    kMinutes,     // (4) minutes outside [min, max]
    kMaxRun,      // (5) days beyond the longest allowed run of shifts
    kMinRun,      // (6) days missing from a run of shifts that is too short
    kMinDaysOff,  // (7) days missing from a run of days off that is too short
    kWeekends,    // (8) weekends worked over the limit
    kDaysOff,     // (9) shifts on days the employee cannot work
    kNumRules
};

const char* rule_name(int rule);

using Violations = std::array<std::int64_t, kNumRules>;

struct Breakdown {
    std::int64_t on_requests = 0;   // weight of shift-on requests not met
    std::int64_t off_requests = 0;  // weight of shift-off requests not met
    std::int64_t under_cover = 0;   // weighted people missing
    std::int64_t over_cover = 0;    // weighted people too many
    Violations violation{};         // amount each rule is broken; all zero for a legal roster

    [[nodiscard]] std::int64_t cost() const { return on_requests + off_requests + under_cover + over_cover; }
    [[nodiscard]] bool legal() const;
    [[nodiscard]] std::string summary() const;
};

Breakdown evaluate(const Instance& inst, const Roster& roster);

// Penalty weight per unit of each rule family. The search minimises cost + sum_r weight[r] * violation[r].
using Weights = std::array<std::int64_t, kNumRules>;
Weights default_weights();

struct Move {
    enum Kind : int { kChange, kSwap, kBlockSwap };
    Kind kind = kChange;
    int i = 0;         // employee
    int j = 0;         // second employee (swap, block swap)
    int day = 0;       // first day
    int length = 1;    // days covered (block swap)
    int shift = kOff;  // new value (change)

    static Move change(int i, int day, int shift) { return {kChange, i, i, day, 1, shift}; }
    static Move swap(int i, int j, int day) { return {kSwap, i, j, day, 1, kOff}; }
    static Move block_swap(int i, int j, int day, int length) { return {kBlockSwap, i, j, day, length, kOff}; }
};

struct Delta {
    std::int64_t cost = 0;
    Violations violation{};
    [[nodiscard]] std::int64_t weighted(const Weights& w) const;
};

class Evaluator {
public:
    Evaluator(const Instance& inst, Roster start);

    [[nodiscard]] const Roster& roster() const { return roster_; }
    [[nodiscard]] const Instance& instance() const { return *inst_; }
    [[nodiscard]] std::int64_t cost() const { return cost_; }
    [[nodiscard]] const Violations& violation() const { return violation_; }
    [[nodiscard]] bool legal() const;
    [[nodiscard]] std::int64_t weighted(const Weights& w) const;
    // People working shift t on day d.
    [[nodiscard]] int cover_count(int d, int t) const {
        return cover_count_[static_cast<std::size_t>(d * inst_->num_shifts() + t)];
    }

    // Change in cost and violations if the move were made. Leaves the roster as it was.
    [[nodiscard]] Delta delta(const Move& m);
    // Makes the move and returns its delta.
    Delta apply(const Move& m);

    // True when the move changes nothing (same shift, or two employees with identical days).
    [[nodiscard]] bool is_null(const Move& m) const;

private:
    struct Cell {
        int i;
        int d;
        int value;
    };
    struct Local {  // terms of one employee that a move can change
        std::int64_t requests = 0;
        Violations violation{};
    };

    void collect(const Move& m, std::vector<Cell>& cells) const;
    Local window_terms(int i, int a, int b) const;
    Local total_terms(int i, const std::vector<Cell>& cells, bool after) const;
    void commit(const std::vector<Cell>& cells);

    const Instance* inst_;  // a pointer, so an Evaluator can be reassigned
    Roster roster_;
    std::vector<int> shift_count_;   // [i * T + t]
    std::vector<int> minutes_;       // [i]
    std::vector<int> weekend_days_;  // [i * W + w]: days worked in weekend w
    std::vector<int> weekends_;      // [i]: weekends with at least one day worked
    std::vector<int> cover_count_;   // [d * T + t]
    std::int64_t cost_ = 0;
    Violations violation_{};
    std::vector<Cell> cells_;  // scratch
    std::vector<Cell> undo_;   // scratch
};

}  // namespace roster

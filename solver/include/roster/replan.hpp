// N5: re-plans one employee's whole roster with everyone else fixed (docs/plan.md section 3.2).
//
// With the other rows fixed, an employee's cost is a sum over days: the change in cover cost from adding them to a
// (day, shift) cell, plus their own requests. Their hard rules are the ones a day-by-day walk can track: the shift
// before (rest), the length of the current run of shifts or days off and whether it touches the start of the
// horizon (run rules), weekends worked and minutes worked. Dynamic programming over days with those as the state finds
// the cheapest row that keeps all of them. The limit on shifts of each type is the one rule left out of the state: it
// is priced instead (Lagrangian relaxation), raising the price of a type until the row stays within its limit.
//
// Minutes are counted in units of the greatest common divisor of the shift lengths, so the walk is exact when that
// gives at most kMaxUnits units; otherwise lengths are rounded to coarser units and the caller re-scores the row.
// Only reachable states are stored, day by day, so long horizons need memory for what is reachable, not for every
// combination.
#pragma once

#include <cstdint>
#include <vector>

#include "roster/instance.hpp"
#include "roster/scorer.hpp"

namespace roster {

struct ReplanResult {
    bool found = false;     // false when no row keeps all of the employee's rules
    std::vector<int> row;   // one value per day, kOff for a day off
    std::int64_t cost = 0;  // cover change plus requests, as the walk counts them
};

class Replanner {
public:
    static constexpr int kMaxUnits = 160;

    explicit Replanner(const Instance& inst);

    // Cheapest row for employee i given the other rows in ev. price_rounds is how many times the shift-type prices may
    // be raised.
    ReplanResult best_row(const Evaluator& ev, int i, int price_rounds = 4);

    // Transitions scored so far, a measure of the work done that does not depend on the machine.
    [[nodiscard]] std::int64_t work() const { return work_; }

private:
    ReplanResult walk(int i, const std::vector<std::int64_t>& price);

    const Instance& inst_;
    std::vector<int> units_;  // per shift type
    int unit_ = 1;            // minutes per unit
    std::int64_t work_ = 0;
    // Per (day, shift): cost of adding employee i, given the other employees. Filled by best_row.
    std::vector<std::int64_t> add_cost_;
    // Scratch for the walk.
    struct Entry {
        std::int32_t state;
        std::int32_t back;  // position of the state it came from in the day before
    };
    std::vector<std::int64_t> cost_now_;
    std::vector<std::int64_t> cost_next_;
    std::vector<std::int32_t> pos_;           // [state]: position in the next day's list
    std::vector<std::vector<Entry>> layers_;  // [day]: states reachable before that day, in order of discovery
};

}  // namespace roster

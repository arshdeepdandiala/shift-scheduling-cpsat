// The employee re-plan must find the cheapest row that keeps the employee's rules. On one-week instances every row
// can be listed, so the walk is checked against the true best.
#include <gtest/gtest.h>

#include <cstdint>
#include <limits>
#include <string>
#include <vector>

#include "helpers.hpp"
#include "roster/replan.hpp"
#include "roster/scorer.hpp"
#include "roster/search_util.hpp"

namespace roster {
namespace {

struct Best {
    bool found = false;
    std::int64_t cost = std::numeric_limits<std::int64_t>::max();
};

// Lists every row of employee i and returns the lowest cost of a roster in which i breaks no rule.
Best brute_force(const Instance& inst, const Roster& start, int i) {
    const int nv = inst.num_shifts() + 1;
    const int h = inst.horizon;
    Best best;
    std::vector<int> row(static_cast<std::size_t>(h), 0);
    Roster r = start;
    for (;;) {
        for (int d = 0; d < h; ++d) r.set(i, d, row[static_cast<std::size_t>(d)] - 1);
        Evaluator ev(inst, r);
        if (ev.employee_violation(i) == 0 && ev.cost() < best.cost) {
            best.found = true;
            best.cost = ev.cost();
        }
        int d = 0;
        while (d < h && ++row[static_cast<std::size_t>(d)] == nv) row[static_cast<std::size_t>(d++)] = 0;
        if (d == h) break;
    }
    return best;
}

// Checks the walk on random one-week instances. With exact true, the shift-type limits are lifted so the walk
// (which prices them rather than tracking them) must match the true best exactly.
int check(bool exact) {
    int matched = 0;
    for (std::uint64_t seed = 1; seed <= 40 && !::testing::Test::HasFailure(); ++seed) {
        Instance inst = test::random_instance(seed, 1, 4, 3);
        if (exact)
            for (auto& s : inst.staff) s.max_shifts.assign(s.max_shifts.size(), inst.horizon);
        Rng rng(seed);
        const Roster start = test::random_roster(inst, rng, 0.5);
        const int i = static_cast<int>(seed % 4);
        const Best want = brute_force(inst, start, i);
        Evaluator ev(inst, start);
        Replanner planner(inst);
        const ReplanResult got = planner.best_row(ev, i);
        const std::string where = inst.name + " employee " + std::to_string(i);
        if (exact) {
            EXPECT_EQ(got.found, want.found) << where;
        }
        if (!got.found) continue;
        Evaluator after(inst, start);
        after.apply_row(i, got.row);
        EXPECT_EQ(after.employee_violation(i), 0) << where;
        EXPECT_GE(after.cost(), want.cost) << where;
        if (exact) {
            EXPECT_EQ(after.cost(), want.cost) << where;
        }
        // The walk's own cost is the change from leaving the employee out, so it differs from the full cost only by
        // a constant: compare it through the delta of the new row.
        Evaluator before(inst, start);
        EXPECT_EQ(before.cost() + before.delta_row(i, got.row).cost, after.cost()) << where;
        if (after.cost() == want.cost) ++matched;
    }
    return matched;
}

TEST(Replan, FindsTheBestLegalRowWhenShiftLimitsAreLoose) {
    EXPECT_GT(check(true), 20);
}

TEST(Replan, KeepsEveryRuleWithShiftLimits) {
    EXPECT_GT(check(false), 10);
}

TEST(Replan, RowMovesMatchTheFullScore) {
    for (std::uint64_t seed = 1; seed <= 20 && !HasFailure(); ++seed) {
        const auto inst = test::random_instance(seed, 1 + static_cast<int>(seed % 4));
        Rng rng(seed);
        Evaluator ev(inst, test::random_roster(inst, rng, 0.5));
        for (int k = 0; k < 50; ++k) {
            const int i = rng.below(inst.num_staff());
            std::vector<int> row(static_cast<std::size_t>(inst.horizon));
            for (int d = 0; d < inst.horizon; ++d)
                row[static_cast<std::size_t>(d)] =
                    rng.unit() < 0.3 ? rng.between(-1, inst.num_shifts() - 1) : ev.roster().get(i, d);
            const auto before = evaluate(inst, ev.roster());
            const Delta d = ev.apply_row(i, row);
            const auto after = evaluate(inst, ev.roster());
            ASSERT_EQ(d.cost, after.cost() - before.cost()) << inst.name << " move " << k;
            ASSERT_EQ(ev.cost(), after.cost());
            for (int r = 0; r < kNumRules; ++r)
                ASSERT_EQ(ev.violation()[static_cast<std::size_t>(r)], after.violation[static_cast<std::size_t>(r)])
                    << rule_name(r);
            std::int64_t sum = 0;
            for (int e = 0; e < inst.num_staff(); ++e) sum += ev.employee_violation(e);
            std::int64_t total = 0;
            for (auto v : after.violation) total += v;
            ASSERT_EQ(sum, total) << "employee violations do not add up";
        }
    }
}

}  // namespace
}  // namespace roster

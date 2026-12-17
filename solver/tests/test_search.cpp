#include <gtest/gtest.h>

#include "helpers.hpp"
#include "roster/greedy.hpp"
#include "roster/hill_climb.hpp"
#include "roster/scorer.hpp"

namespace roster {
namespace {

// The optimum of the mini instance, proved by CP-SAT on the same model during development.
constexpr std::int64_t kMiniOptimum = 8;

TEST(Greedy, FillsTheMiniInstanceLegally) {
    const auto inst = test::mini();
    const auto b = evaluate(inst, greedy(inst));
    EXPECT_TRUE(b.legal()) << b.summary();
    EXPECT_LE(b.cost(), 108);
}

TEST(Greedy, NeverPutsTwoShiftsOrWorkOnDaysOff) {
    for (std::uint64_t s = 1; s <= 10; ++s) {
        const auto inst = test::random_instance(s, 4, 10, 4);
        const auto b = evaluate(inst, greedy(inst));
        EXPECT_EQ(b.violation[kDaysOff], 0) << inst.name;
        EXPECT_EQ(b.violation[kRest], 0) << inst.name;
    }
}

TEST(HillClimb, ReachesTheMiniOptimumFromAnEmptyRoster) {
    const auto inst = test::mini();
    SearchOptions opt;
    opt.time_limit = 2.0;
    const auto res = hill_climb(inst, Roster(inst), opt);
    EXPECT_TRUE(res.breakdown.legal()) << res.breakdown.summary();
    EXPECT_EQ(res.breakdown.cost(), kMiniOptimum) << res.roster.grid(inst);
}

TEST(HillClimb, IsRepeatableForASeed) {
    const auto inst = test::random_instance(3, 4, 10, 3);
    SearchOptions opt;
    opt.time_limit = 60.0;
    opt.max_moves = 500;
    opt.seed = 42;
    const auto a = hill_climb(inst, greedy(inst), opt);
    const auto b = hill_climb(inst, greedy(inst), opt);
    EXPECT_EQ(a.roster, b.roster);
    EXPECT_EQ(a.moves, b.moves);
}

TEST(HillClimb, NeverEndsWorseThanItsStart) {
    for (std::uint64_t s = 1; s <= 5; ++s) {
        const auto inst = test::random_instance(s, 2, 8, 3);
        const auto start = greedy(inst);
        const auto b0 = evaluate(inst, start);
        SearchOptions opt;
        opt.time_limit = 60.0;
        opt.max_moves = 500;
        const auto res = hill_climb(inst, start, opt);
        const auto w = opt.weights;
        auto weighted = [&](const Breakdown& b) {
            std::int64_t v = b.cost();
            for (int r = 0; r < kNumRules; ++r)
                v += w[static_cast<std::size_t>(r)] * b.violation[static_cast<std::size_t>(r)];
            return v;
        };
        if (b0.legal()) {
            EXPECT_TRUE(res.breakdown.legal());
            EXPECT_LE(res.breakdown.cost(), b0.cost());
        } else if (!res.breakdown.legal()) {
            EXPECT_LE(weighted(res.breakdown), weighted(b0));
        }
    }
}

}  // namespace
}  // namespace roster

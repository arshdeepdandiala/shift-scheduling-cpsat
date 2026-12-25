#include <gtest/gtest.h>

#include "helpers.hpp"
#include "roster/greedy.hpp"
#include "roster/hill_climb.hpp"
#include "roster/scorer.hpp"
#include "roster/tabu.hpp"

namespace roster {
namespace {

TabuOptions quick(std::int64_t iterations, std::uint64_t seed = 1) {
    TabuOptions opt;
    opt.base.time_limit = 60.0;
    opt.base.max_moves = iterations;  // iterations, so runs repeat exactly
    opt.base.seed = seed;
    opt.candidates = 100;
    return opt;
}

TEST(Tabu, ReachesTheMiniOptimumFromAnEmptyRoster) {
    const auto inst = test::mini();
    const auto res = tabu_search(inst, Roster(inst), quick(3000));
    EXPECT_TRUE(res.breakdown.legal()) << res.breakdown.summary();
    EXPECT_EQ(res.breakdown.cost(), 8) << res.roster.grid(inst);
    ASSERT_FALSE(res.history.empty());
    EXPECT_EQ(res.history.back().cost, 8);
}

TEST(Tabu, TheOldCellMemoryStillWorks) {
    const auto inst = test::mini();
    auto opt = quick(3000);
    opt.tabu_attribute = TabuOptions::Attribute::kCell;
    const auto res = tabu_search(inst, Roster(inst), opt);
    EXPECT_TRUE(res.breakdown.legal()) << res.breakdown.summary();
    EXPECT_EQ(res.breakdown.cost(), 8) << res.roster.grid(inst);
}

TEST(Tabu, MemoryRuleChangesTheSearch) {
    const auto inst = test::random_instance(4, 4, 12, 3);
    auto cell = quick(800, 3);
    cell.tabu_attribute = TabuOptions::Attribute::kCell;
    const auto a = tabu_search(inst, greedy(inst), quick(800, 3));
    const auto b = tabu_search(inst, greedy(inst), cell);
    EXPECT_NE(a.roster, b.roster);  // same seed and start: only the memory rule differs
}

TEST(Tabu, IsRepeatableForASeed) {
    const auto inst = test::random_instance(5, 4, 12, 3);
    const auto a = tabu_search(inst, greedy(inst), quick(800, 9));
    const auto b = tabu_search(inst, greedy(inst), quick(800, 9));
    EXPECT_EQ(a.roster, b.roster);
    EXPECT_EQ(a.moves, b.moves);
    EXPECT_EQ(a.iterations, 800);
}

TEST(Tabu, ReportsTheScoreOfTheRosterItReturns) {
    for (std::uint64_t s = 1; s <= 5; ++s) {
        const auto inst = test::random_instance(s, 2, 8, 3);
        const auto res = tabu_search(inst, greedy(inst), quick(500, s));
        const auto b = evaluate(inst, res.roster);
        EXPECT_EQ(b.cost(), res.breakdown.cost());
        EXPECT_EQ(b.legal(), res.breakdown.legal());
        if (!res.history.empty()) {
            EXPECT_TRUE(b.legal());
            EXPECT_EQ(res.history.back().cost, b.cost());
            for (std::size_t k = 1; k < res.history.size(); ++k)
                EXPECT_LT(res.history[k].cost, res.history[k - 1].cost);
        }
    }
}

TEST(Tabu, NeverWorseThanALegalStart) {
    for (std::uint64_t s = 1; s <= 5; ++s) {
        const auto inst = test::random_instance(s, 2, 8, 3);
        SearchOptions h;
        h.time_limit = 60.0;
        h.max_moves = 300;
        const auto start = hill_climb(inst, greedy(inst), h).roster;
        const auto b0 = evaluate(inst, start);
        if (!b0.legal()) continue;
        const auto res = tabu_search(inst, start, quick(500, s));
        EXPECT_TRUE(res.breakdown.legal());
        EXPECT_LE(res.breakdown.cost(), b0.cost());
    }
}

TEST(Tabu, EachPartCanBeSwitchedOff) {
    const auto inst = test::mini();
    for (int part = 0; part < 5; ++part) {
        auto opt = quick(2000);
        opt.block_moves = part != 0;
        opt.adaptive_penalties = part != 1;
        opt.restarts = part != 2;
        opt.pair_moves = part != 3;
        opt.replans = part != 4;
        const auto res = tabu_search(inst, Roster(inst), opt);
        EXPECT_TRUE(res.breakdown.legal()) << "part " << part;
        if (part == 2) {
            EXPECT_EQ(res.restarts, 0);
        }
        if (part == 4) {
            EXPECT_EQ(res.replans, 0);
        }
    }
}

TEST(Tabu, ChainsKeepTheScoreRightAndNeverHurtALegalStart) {
    std::int64_t kept = 0;
    for (std::uint64_t s = 1; s <= 5; ++s) {
        const auto inst = test::random_instance(s, 3, 14, 3);
        SearchOptions h;
        h.time_limit = 60.0;
        h.max_moves = 300;
        const auto start = hill_climb(inst, greedy(inst), h).roster;
        const auto b0 = evaluate(inst, start);
        auto opt = quick(1500, s);
        opt.chains = true;
        opt.chain_period = 5;
        const auto res = tabu_search(inst, start, opt);
        kept += res.chains;
        const auto b = evaluate(inst, res.roster);
        EXPECT_EQ(b.cost(), res.breakdown.cost());
        EXPECT_EQ(b.legal(), res.breakdown.legal());
        if (b0.legal()) {
            EXPECT_TRUE(b.legal());
            EXPECT_LE(b.cost(), b0.cost());
        }
    }
    EXPECT_GT(kept, 0);  // the chains ran and some were kept
}

}  // namespace
}  // namespace roster

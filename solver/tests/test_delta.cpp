// The fast move scores must equal the change in the full score, for every kind of move, on many random rosters.
#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <string>

#include "helpers.hpp"
#include "roster/scorer.hpp"
#include "roster/search_util.hpp"

namespace roster {
namespace {

Move random_move(const Instance& inst, Rng& rng) {
    const int n = inst.num_staff();
    const int h = inst.horizon;
    const int i = rng.below(n);
    int j = rng.below(n - 1);
    if (j >= i) ++j;
    switch (rng.below(4)) {
        case 0:
            return Move::change(i, rng.below(h), rng.between(-1, inst.num_shifts() - 1));
        case 3: {
            if (h < 2) return Move::change(i, 0, rng.between(-1, inst.num_shifts() - 1));
            const int d1 = rng.below(h);
            int d2 = std::clamp(d1 + rng.between(-7, 7), 0, h - 1);
            if (d2 == d1) d2 = d1 > 0 ? d1 - 1 : 1;
            return Move::pair(i, d1, rng.between(-1, inst.num_shifts() - 1), d2,
                              rng.between(-1, inst.num_shifts() - 1));
        }
        case 1:
            return Move::swap(i, j, rng.below(h));
        default: {
            const int len = rng.between(2, std::min(7, h));
            return Move::block_swap(i, j, rng.between(0, h - len), len);
        }
    }
}

void expect_same(const Breakdown& full, const Evaluator& ev, const std::string& where) {
    ASSERT_EQ(full.cost(), ev.cost()) << where;
    for (int r = 0; r < kNumRules; ++r)
        ASSERT_EQ(full.violation[static_cast<std::size_t>(r)], ev.violation()[static_cast<std::size_t>(r)])
            << rule_name(r) << " " << where;
}

// Makes random moves, checking each against the full score. Returns, per rule, how many moves changed it, so the
// caller can check that every rule was exercised.
std::array<int, kNumRules> check_random_moves(const Instance& inst, std::uint64_t seed, int moves) {
    std::array<int, kNumRules> changed{};
    Rng rng(seed);
    Evaluator ev(inst, test::random_roster(inst, rng, rng.unit()));
    expect_same(evaluate(inst, ev.roster()), ev, "at start");
    if (::testing::Test::HasFailure()) return changed;
    for (int k = 0; k < moves; ++k) {
        const Move m = random_move(inst, rng);
        const auto before = evaluate(inst, ev.roster());
        const Roster kept = ev.roster();
        const Delta d = ev.delta(m);
        EXPECT_EQ(ev.roster(), kept) << "delta() changed the roster";
        const Delta made = ev.apply(m);
        const auto after = evaluate(inst, ev.roster());
        const std::string where = inst.name + " move " + std::to_string(k) + " kind " + std::to_string(m.kind);
        EXPECT_EQ(d.cost, after.cost() - before.cost()) << where;
        EXPECT_EQ(made.cost, d.cost) << where;
        for (int r = 0; r < kNumRules; ++r) {
            const auto ru = static_cast<std::size_t>(r);
            EXPECT_EQ(d.violation[ru], after.violation[ru] - before.violation[ru]) << rule_name(r) << " " << where;
            if (d.violation[ru] != 0) ++changed[ru];
        }
        expect_same(after, ev, where);
        if (::testing::Test::HasFailure()) break;
    }
    return changed;
}

TEST(Delta, MatchesFullScoreOnMini) {
    check_random_moves(test::mini(), 7, 3000);
}

TEST(Delta, MatchesFullScoreOnRandomInstances) {
    std::array<int, kNumRules> changed{};
    for (std::uint64_t s = 1; s <= 20 && !HasFailure(); ++s) {
        const auto inst = test::random_instance(s, 1 + static_cast<int>(s % 4), 6, 3, s % 2 == 0);
        const auto c = check_random_moves(inst, s, 500);
        for (std::size_t r = 0; r < c.size(); ++r) changed[r] += c[r];
    }
    for (int r = 0; r < kNumRules; ++r)
        EXPECT_GT(changed[static_cast<std::size_t>(r)], 0) << rule_name(r) << " never moved";
}

TEST(Delta, NullMovesChangeNothing) {
    const auto inst = test::mini();
    Evaluator ev(inst, test::from_rows(inst, test::kBase));
    const int e = inst.shift_index("E");
    const Move same = Move::change(0, 0, e);  // A already works E on day 0
    EXPECT_TRUE(ev.is_null(same));
    EXPECT_EQ(ev.delta(same).cost, 0);
    EXPECT_TRUE(ev.is_null(Move::swap(0, 2, 6)));  // both off on Sunday
    EXPECT_FALSE(ev.is_null(Move::swap(0, 1, 0)));
}

}  // namespace
}  // namespace roster

// The full scorer against the cases worked out by hand in tests/test_checker.py.
#include <gtest/gtest.h>

#include <string>

#include "helpers.hpp"
#include "roster/instance.hpp"
#include "roster/scorer.hpp"

namespace roster {
namespace {

TEST(Scorer, BaseRosterIsLegalAndScoredByHand) {
    const auto inst = test::mini();
    const auto b = evaluate(inst, test::from_rows(inst, test::kBase));
    EXPECT_TRUE(b.legal()) << b.summary();
    EXPECT_EQ(b.on_requests, 3);
    EXPECT_EQ(b.off_requests, 5);
    EXPECT_EQ(b.under_cover, 100);
    EXPECT_EQ(b.over_cover, 0);
    EXPECT_EQ(b.cost(), 108);
}

TEST(Scorer, OverCover) {
    const auto inst = test::mini();
    const auto b = evaluate(inst, test::with_row(inst, "B", "E E - - E E -"));
    EXPECT_TRUE(b.legal());
    EXPECT_EQ(b.over_cover, 2);
    EXPECT_EQ(b.under_cover, 200);
}

struct RuleCase {
    std::string staff;
    std::string row;
    Rule rule;
    std::int64_t amount;
};

class EachRule : public ::testing::TestWithParam<RuleCase> {};

TEST_P(EachRule, IsCountedOnItsOwn) {
    const auto inst = test::mini();
    const auto& c = GetParam();
    const auto b = evaluate(inst, test::with_row(inst, c.staff, c.row));
    EXPECT_FALSE(b.legal());
    for (int r = 0; r < kNumRules; ++r) {
        const auto expected = r == c.rule ? c.amount : 0;
        EXPECT_EQ(b.violation[static_cast<std::size_t>(r)], expected) << rule_name(r) << " in " << b.summary();
    }
}

INSTANTIATE_TEST_SUITE_P(
    Mini, EachRule,
    ::testing::Values(RuleCase{"B", "L E - - E E -", kRest, 1}, RuleCase{"B", "L L - - E L -", kMaxShifts, 1},
                      RuleCase{"A", "E - - - - - -", kMinutes, 480}, RuleCase{"A", "E E E E - - -", kMaxRun, 1},
                      RuleCase{"B", "L L - - E - -", kMinRun, 1}, RuleCase{"B", "L L - E E - -", kMinDaysOff, 1},
                      RuleCase{"A", "- - - E E E -", kDaysOff, 1}),
    [](const auto& p) { return std::string(rule_name(p.param.rule)); });

TEST(Scorer, WeekendLimit) {
    auto inst = test::mini();
    inst.staff[static_cast<std::size_t>(inst.staff_index("B"))].max_weekends = 0;
    const auto b = evaluate(inst, test::from_rows(inst, test::kBase));
    EXPECT_EQ(b.violation[kWeekends], 1);
    EXPECT_EQ(b.cost(), 108);
}

TEST(Scorer, RunsTouchingTheEdgesAreNotTooShort) {
    const auto inst = test::mini();
    EXPECT_TRUE(evaluate(inst, test::with_row(inst, "B", "L - - - E E L")).legal());
}

TEST(Scorer, MaxRunCountsFromTheStart) {
    const auto inst = test::mini();
    EXPECT_TRUE(evaluate(inst, test::with_row(inst, "C", "- - E E E E E")).legal());
    EXPECT_EQ(evaluate(inst, test::with_row(inst, "A", "E E E E - - -")).violation[kMaxRun], 1);
}

// The business-case rules, on tests/data/ontario.txt and the cases worked out by hand in tests/test_business_case.py.
Instance ontario() {
    return read_instance(std::string(ROSTER_TEST_DATA_DIR) + "/ontario.txt");
}

Breakdown ontario_row(const Instance& inst, const std::string& a,
                      const std::string& b = "- - - - - - - - - - - - - -") {
    return evaluate(inst, test::from_rows(inst, {{"A", a}, {"B", b}}));
}

TEST(Ontario, WeeklyMinutesCountsTheMinutesOver) {
    const auto inst = ontario();
    EXPECT_EQ(ontario_row(inst, "D D D D D - - D D D D D - -").violation[kWeeklyMinutes], 0);
    EXPECT_EQ(ontario_row(inst, "D D D D D D - D D D D D - -").violation[kWeeklyMinutes], 480);
}

TEST(Ontario, WeeklyRestTakesTwentyFourHoursEachWeekOrFortyEightInTwo) {
    auto inst = ontario();
    inst.ontario.max_weekly_minutes = 0;
    EXPECT_EQ(ontario_row(inst, "D D D - D D D D D D D D D D").violation[kWeeklyRest], 1);
    EXPECT_EQ(ontario_row(inst, "D D D - - D D D D D D D D D").violation[kWeeklyRest], 0);
    EXPECT_EQ(ontario_row(inst, "D D D - D D D D D D - D D D").violation[kWeeklyRest], 0);
    EXPECT_EQ(ontario_row(inst, "D D D - D D N - D D D D D D").violation[kWeeklyRest],
              0);  // exactly 24 h after the night
}

TEST(Ontario, FairnessScalesPartTimeStaffToFullTime) {
    auto inst = ontario();
    inst.fairness_weight = 3;
    const auto b = ontario_row(inst, "N - - - N - - - - - - - - -", "N - - - - D - - - - - - - -");
    EXPECT_EQ(b.spread, 2 * 200 - 2 * 100);
    EXPECT_EQ(b.fairness, 3 * b.spread);
    EXPECT_EQ(b.cost(), b.base_cost() + b.fairness);
}

}  // namespace
}  // namespace roster

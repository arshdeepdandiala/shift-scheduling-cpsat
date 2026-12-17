#include <gtest/gtest.h>

#include <filesystem>
#include <stdexcept>

#include "helpers.hpp"
#include "roster/instance.hpp"
#include "roster/roster.hpp"

namespace roster {
namespace {

TEST(Instance, ParsesMini) {
    const auto inst = test::mini();
    EXPECT_EQ(inst.name, "mini");
    EXPECT_EQ(inst.horizon, 7);
    ASSERT_EQ(inst.num_shifts(), 2);
    ASSERT_EQ(inst.num_staff(), 3);
    EXPECT_EQ(inst.num_weekends(), 1);
    EXPECT_EQ(inst.weekend_of(5), 0);
    EXPECT_EQ(inst.weekend_of(6), 0);
    EXPECT_EQ(inst.weekend_of(4), -1);

    const int e = inst.shift_index("E");
    const int l = inst.shift_index("L");
    EXPECT_EQ(inst.shifts[static_cast<std::size_t>(e)].minutes, 480);
    EXPECT_TRUE(inst.shifts[static_cast<std::size_t>(l)].cannot_follow[static_cast<std::size_t>(e)]);
    EXPECT_FALSE(inst.shifts[static_cast<std::size_t>(e)].cannot_follow[static_cast<std::size_t>(l)]);

    const auto& b = inst.staff[static_cast<std::size_t>(inst.staff_index("B"))];
    EXPECT_EQ(b.max_shifts[static_cast<std::size_t>(l)], 2);
    EXPECT_EQ(b.max_minutes, 2400);
    EXPECT_EQ(b.min_minutes, 960);
    EXPECT_EQ(b.max_consecutive_shifts, 3);
    EXPECT_EQ(b.min_consecutive_shifts, 2);
    EXPECT_EQ(b.min_consecutive_days_off, 2);
    EXPECT_EQ(b.max_weekends, 1);

    const auto& c = inst.staff[static_cast<std::size_t>(inst.staff_index("C"))];
    EXPECT_TRUE(c.day_off[0]);
    EXPECT_TRUE(c.day_off[1]);
    EXPECT_FALSE(c.day_off[2]);

    ASSERT_EQ(inst.on_requests(inst.staff_index("B"), 2).size(), 1U);
    EXPECT_EQ(inst.on_requests(inst.staff_index("B"), 2)[0].weight, 3);
    ASSERT_EQ(inst.off_requests(inst.staff_index("C"), 3).size(), 1U);
    EXPECT_EQ(inst.cover(3, e).requirement, 2);
    EXPECT_EQ(inst.cover(3, e).weight_under, 100);
    EXPECT_EQ(inst.cover(2, e).requirement, 0);
}

TEST(Instance, RejectsBadInput) {
    EXPECT_THROW(parse_instance("SECTION_HORIZON\n7\n", "x"), std::runtime_error);  // no shifts or staff
    const std::string ok =
        "SECTION_HORIZON\n7\nSECTION_SHIFTS\nE,480,\nSECTION_STAFF\nA,E=7,2400,0,5,1,1,1\n"
        "SECTION_DAYS_OFF\nSECTION_SHIFT_ON_REQUESTS\nSECTION_SHIFT_OFF_REQUESTS\nSECTION_COVER\n";
    EXPECT_NO_THROW(parse_instance(ok, "ok"));
    EXPECT_THROW(parse_instance(ok + "0,X,1,100,1\n", "x"), std::runtime_error);  // unknown shift
    EXPECT_THROW(parse_instance(ok + "9,E,1,100,1\n", "x"), std::runtime_error);  // day outside the horizon
}

TEST(Roster, XmlRoundTrip) {
    const auto inst = test::mini();
    const auto r = test::from_rows(inst, test::kBase);
    const auto path = std::filesystem::path(::testing::TempDir()) / "mini.roster";
    write_roster_xml(r, inst, path);
    EXPECT_EQ(read_roster_xml(path, inst), r);
}

TEST(Roster, XmlAcceptsTheFormsXmlAllows) {
    // A wrapper whose name starts with "Employee", single quotes, spaces around '=', other attributes, whitespace in
    // tags, an empty employee and a comment: all are valid XML and must read the same as the plain form.
    const auto inst = test::mini();
    const auto r = parse_roster_xml(
        "<?xml version='1.0'?>\n<!-- <Employee ID=\"A\"><Assign><Day>6</Day><Shift>L</Shift></Assign></Employee> -->"
        "<Roster><SchedulingPeriodFile>mini.ros</SchedulingPeriodFile><Employees>"
        "<Employee Name='x' ID = 'A' >\n<Assign >\n<Day> 0 </Day>\n<Shift>E</Shift></Assign></Employee>"
        "<Employee ID=\"C\"/></Employees></Roster>",
        inst);
    Roster expected(inst);
    expected.set(inst.staff_index("A"), 0, inst.shift_index("E"));
    EXPECT_EQ(r, expected);
}

TEST(Roster, XmlRejectsClashesAndUnknownIds) {
    const auto inst = test::mini();
    EXPECT_THROW(parse_roster_xml("<Roster><Employee ID=\"C\"><Assign><Day>3</Day><Shift>E</Shift></Assign>"
                                  "<Assign><Day>3</Day><Shift>L</Shift></Assign></Employee></Roster>",
                                  inst),
                 std::runtime_error);
    EXPECT_THROW(parse_roster_xml("<Roster><Employee ID=\"A\"><Assign><Day>0</Day><Shift>X</Shift></Assign>"
                                  "</Employee></Roster>",
                                  inst),
                 std::runtime_error);
    EXPECT_THROW(parse_roster_xml("<Roster><Employee ID=\"Z\"><Assign><Day>0</Day><Shift>E</Shift></Assign>"
                                  "</Employee></Roster>",
                                  inst),
                 std::runtime_error);
}

}  // namespace
}  // namespace roster

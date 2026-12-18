// Instances in the text format of the Curtois and Qu (2014) staff scheduling benchmark.
//
// The same format is read by the Python package (src/shiftsched/instance.py). Days are numbered from zero and every
// horizon starts on a Monday. Shifts and staff are stored by index; kOff stands for a day off.
//
// The business case (docs/plan.md section 2.4) adds two optional sections that the benchmark files do not have:
// SECTION_SHIFT_TIMES (start time of each shift, and whether it is an unpopular shift) and SECTION_ONTARIO (the
// weekly hours limit, the weekly rest rule and the full-time contract used to compare staff for fairness).
#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace roster {

inline constexpr int kOff = -1;

struct Shift {
    std::string id;
    int minutes = 0;
    std::vector<bool> cannot_follow;  // cannot_follow[t]: shift t may not be worked the day after this one
    int start = -1;                   // minutes after midnight; -1 when the file gives no times
    bool unpopular = false;           // counts towards fairness (night shifts in the business case)
};

struct Staff {
    std::string id;
    std::vector<int> max_shifts;  // per shift type
    int max_minutes = 0;
    int min_minutes = 0;
    int max_consecutive_shifts = 0;
    int min_consecutive_shifts = 0;
    int min_consecutive_days_off = 0;
    int max_weekends = 0;
    std::vector<bool> day_off;  // per day of the horizon
    int fairness_coef = 0;  // 100 * full-time minutes / max_minutes: scales unpopular shifts to a full-time contract
};

// Ontario hours-of-work rules (business case only; all off for the benchmark).
struct Ontario {
    int max_weekly_minutes = 0;  // most minutes in each Monday-Sunday week; 0 for no limit
    bool weekly_rest = false;    // 24 hours off in each week, or 48 hours off in each block of two weeks
    int full_time_minutes = 0;   // contract minutes of a full-time employee over the horizon; 0 turns fairness off
};

struct Request {
    int shift = 0;
    int weight = 0;
};

struct Cover {
    int requirement = 0;
    int weight_under = 0;
    int weight_over = 0;
};

class Instance {
public:
    std::string name;
    int horizon = 0;
    std::vector<Shift> shifts;
    std::vector<Staff> staff;
    Ontario ontario;
    // Points per 0.01 of fairness spread (docs/plan.md section 2.4). Not in the file: the caller sets it.
    std::int64_t fairness_weight = 0;

    [[nodiscard]] int num_shifts() const { return static_cast<int>(shifts.size()); }
    [[nodiscard]] int num_staff() const { return static_cast<int>(staff.size()); }
    [[nodiscard]] int num_weekends() const { return num_weekends_; }

    // Weekend index of a day (Saturday or Sunday), or -1.
    [[nodiscard]] int weekend_of(int day) const { return weekend_of_[idx(day)]; }

    // Cover target for (day, shift); requirement and weights are zero when the file lists none.
    [[nodiscard]] const Cover& cover(int day, int shift) const { return cover_[idx(day * num_shifts() + shift)]; }

    // Shift-on and shift-off requests of employee i on day d.
    [[nodiscard]] const std::vector<Request>& on_requests(int i, int d) const { return on_[idx(i * horizon + d)]; }
    [[nodiscard]] const std::vector<Request>& off_requests(int i, int d) const { return off_[idx(i * horizon + d)]; }

    [[nodiscard]] int shift_index(std::string_view id) const;  // -1 if unknown
    [[nodiscard]] int staff_index(std::string_view id) const;  // -1 if unknown

    friend Instance parse_instance(std::string_view text, std::string name);

private:
    static std::size_t idx(int k) { return static_cast<std::size_t>(k); }
    int num_weekends_ = 0;
    std::vector<int> weekend_of_;
    std::vector<Cover> cover_;
    std::vector<std::vector<Request>> on_;
    std::vector<std::vector<Request>> off_;
};

// Throws std::runtime_error with the offending line on any format error.
Instance parse_instance(std::string_view text, std::string name);
Instance read_instance(const std::filesystem::path& path);

}  // namespace roster

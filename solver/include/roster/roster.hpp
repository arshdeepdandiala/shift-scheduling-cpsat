// A roster: the shift index each employee works on each day, or kOff.
#pragma once

#include <filesystem>
#include <string>
#include <vector>

#include "roster/instance.hpp"

namespace roster {

class Roster {
public:
    Roster() = default;
    Roster(int staff, int horizon)
        : staff_(staff), horizon_(horizon), cells_(static_cast<std::size_t>(staff * horizon), kOff) {}
    explicit Roster(const Instance& inst) : Roster(inst.num_staff(), inst.horizon) {}

    [[nodiscard]] int staff() const { return staff_; }
    [[nodiscard]] int horizon() const { return horizon_; }
    [[nodiscard]] int get(int i, int d) const { return cells_[at(i, d)]; }
    void set(int i, int d, int shift) { cells_[at(i, d)] = shift; }
    [[nodiscard]] bool works(int i, int d) const { return get(i, d) != kOff; }

    bool operator==(const Roster&) const = default;

    // One row per employee, "-" for a day off, e.g. "A: E E - L".
    [[nodiscard]] std::string grid(const Instance& inst) const;

private:
    [[nodiscard]] std::size_t at(int i, int d) const { return static_cast<std::size_t>(i * horizon_ + d); }
    int staff_ = 0;
    int horizon_ = 0;
    std::vector<int> cells_;
};

// The benchmark's XML roster format: <Roster><Employee ID="A"><Assign><Day>0</Day><Shift>E</Shift></Assign>...
// Reading throws on unknown staff or shifts, a day outside the horizon, or two shifts on one day.
Roster read_roster_xml(const std::filesystem::path& path, const Instance& inst);
Roster parse_roster_xml(const std::string& text, const Instance& inst);
void write_roster_xml(const Roster& roster, const Instance& inst, const std::filesystem::path& path);

}  // namespace roster

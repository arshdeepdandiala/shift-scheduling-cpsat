// Shared by the tests: the mini instance, rosters written as rows of shift ids, and random instances.
#pragma once

#include <map>
#include <sstream>
#include <string>

#include "roster/instance.hpp"
#include "roster/roster.hpp"
#include "roster/search_util.hpp"

namespace roster::test {

inline Instance mini() {
    return read_instance(std::string(ROSTER_TEST_DATA_DIR) + "/mini.txt");
}

// The feasible roster of tests/test_checker.py, scored 108 by hand.
inline const std::map<std::string, std::string> kBase = {
    {"A", "E E E - - - -"},
    {"B", "L L - - E E -"},
    {"C", "- - - E - - -"},
};

inline Roster from_rows(const Instance& inst, const std::map<std::string, std::string>& rows) {
    Roster r(inst);
    for (const auto& [id, row] : rows) {
        const int i = inst.staff_index(id);
        std::istringstream in(row);
        std::string cell;
        for (int d = 0; in >> cell; ++d) r.set(i, d, cell == "-" ? kOff : inst.shift_index(cell));
    }
    return r;
}

inline Roster with_row(const Instance& inst, const std::string& id, const std::string& row) {
    auto rows = kBase;
    rows[id] = row;
    return from_rows(inst, rows);
}

// A random instance in the benchmark's text format, small enough that every rule is often broken.
// With ontario, adds the business-case sections (shift times, the Ontario rules) and a fairness weight.
inline Instance random_instance(std::uint64_t seed, int weeks = 2, int staff = 6, int shifts = 3,
                                bool ontario = false) {
    Rng rng(seed);
    const int h = 7 * weeks;
    std::ostringstream s;
    s << "SECTION_HORIZON\n" << h << "\n\nSECTION_SHIFTS\n";
    for (int t = 0; t < shifts; ++t) {
        s << static_cast<char>('A' + t) << "," << 60 * rng.between(4, 10) << ",";
        bool first = true;
        for (int u = 0; u < shifts; ++u) {
            if (rng.unit() < 0.3) {
                s << (first ? "" : "|") << static_cast<char>('A' + u);
                first = false;
            }
        }
        s << "\n";
    }
    s << "\nSECTION_STAFF\n";
    for (int i = 0; i < staff; ++i) {
        s << "S" << i << ",";
        for (int t = 0; t < shifts; ++t) s << (t ? "|" : "") << static_cast<char>('A' + t) << "=" << rng.between(1, h);
        const int max_min = 480 * rng.between(h / 3, h);
        s << "," << max_min << "," << rng.between(0, max_min / 2) << "," << rng.between(2, 6) << ","
          << rng.between(1, 3) << "," << rng.between(1, 3) << "," << rng.between(0, weeks) << "\n";
    }
    s << "\nSECTION_DAYS_OFF\n";
    for (int i = 0; i < staff; ++i) {
        s << "S" << i;
        for (int d = 0; d < h; ++d)
            if (rng.unit() < 0.1) s << "," << d;
        s << "\n";
    }
    s << "\nSECTION_SHIFT_ON_REQUESTS\n";
    for (int k = 0; k < staff * 2; ++k)
        s << "S" << rng.below(staff) << "," << rng.below(h) << "," << static_cast<char>('A' + rng.below(shifts)) << ","
          << rng.between(1, 3) << "\n";
    s << "\nSECTION_SHIFT_OFF_REQUESTS\n";
    for (int k = 0; k < staff * 2; ++k)
        s << "S" << rng.below(staff) << "," << rng.below(h) << "," << static_cast<char>('A' + rng.below(shifts)) << ","
          << rng.between(1, 3) << "\n";
    s << "\nSECTION_COVER\n";
    for (int d = 0; d < h; ++d)
        for (int t = 0; t < shifts; ++t)
            s << d << "," << static_cast<char>('A' + t) << "," << rng.between(0, 3) << ",100,1\n";
    if (!ontario) return parse_instance(s.str(), "random" + std::to_string(seed));
    s << "\nSECTION_SHIFT_TIMES\n";
    for (int t = 0; t < shifts; ++t)
        s << static_cast<char>('A' + t) << "," << 60 * rng.below(24) << "," << (rng.unit() < 0.4 ? 1 : 0) << "\n";
    s << "\nSECTION_ONTARIO\nMaxWeeklyMinutes," << 480 * rng.between(2, 5) << "\nWeeklyRest,1\nFullTimeMinutes,"
      << 480 * 5 * weeks << "\n";
    auto inst = parse_instance(s.str(), "ontario" + std::to_string(seed));
    inst.fairness_weight = rng.between(1, 5);
    return inst;
}

inline Roster random_roster(const Instance& inst, Rng& rng, double work = 0.5) {
    Roster r(inst);
    for (int i = 0; i < inst.num_staff(); ++i)
        for (int d = 0; d < inst.horizon; ++d)
            if (rng.unit() < work) r.set(i, d, rng.below(inst.num_shifts()));
    return r;
}

}  // namespace roster::test

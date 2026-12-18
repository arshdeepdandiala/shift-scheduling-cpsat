#include "roster/instance.hpp"

#include <array>
#include <charconv>
#include <fstream>
#include <map>
#include <sstream>
#include <stdexcept>

namespace roster {
namespace {

constexpr std::array<std::string_view, 7> kSections = {"SECTION_HORIZON",
                                                       "SECTION_SHIFTS",
                                                       "SECTION_STAFF",
                                                       "SECTION_DAYS_OFF",
                                                       "SECTION_SHIFT_ON_REQUESTS",
                                                       "SECTION_SHIFT_OFF_REQUESTS",
                                                       "SECTION_COVER"};
// Business case only (docs/plan.md section 2.4).
constexpr std::array<std::string_view, 2> kOptionalSections = {"SECTION_SHIFT_TIMES", "SECTION_ONTARIO"};

std::string_view trim(std::string_view s) {
    const auto first = s.find_first_not_of(" \t\r\n");
    if (first == std::string_view::npos) return {};
    const auto last = s.find_last_not_of(" \t\r\n");
    return s.substr(first, last - first + 1);
}

std::vector<std::string_view> split(std::string_view s, char sep) {
    std::vector<std::string_view> out;
    std::size_t start = 0;
    while (true) {
        const auto pos = s.find(sep, start);
        out.push_back(trim(s.substr(start, pos == std::string_view::npos ? std::string_view::npos : pos - start)));
        if (pos == std::string_view::npos) break;
        start = pos + 1;
    }
    return out;
}

int to_int(std::string_view s, std::string_view line) {
    int value = 0;
    const auto [ptr, ec] = std::from_chars(s.data(), s.data() + s.size(), value);
    if (ec != std::errc{} || ptr != s.data() + s.size())
        throw std::runtime_error("not an integer: '" + std::string(s) + "' in line: " + std::string(line));
    return value;
}

std::vector<std::string_view> fields(std::string_view line, std::size_t n) {
    auto parts = split(line, ',');
    if (parts.size() != n)
        throw std::runtime_error("expected " + std::to_string(n) + " fields in line: " + std::string(line));
    return parts;
}

std::size_t ux(int k) {
    return static_cast<std::size_t>(k);
}

}  // namespace

int Instance::shift_index(std::string_view id) const {
    for (int t = 0; t < num_shifts(); ++t)
        if (shifts[ux(t)].id == id) return t;
    return -1;
}

int Instance::staff_index(std::string_view id) const {
    for (int i = 0; i < num_staff(); ++i)
        if (staff[ux(i)].id == id) return i;
    return -1;
}

Instance parse_instance(std::string_view text, std::string name) {
    std::map<std::string_view, std::vector<std::string_view>> sec;
    std::string_view current;
    for (auto raw : split(text, '\n')) {
        const auto line = trim(raw);
        if (line.empty() || line.front() == '#') continue;
        if (line.starts_with("SECTION_")) {
            bool known = false;
            for (auto s : kSections) known = known || s == line;
            for (auto s : kOptionalSections) known = known || s == line;
            if (!known) throw std::runtime_error("unknown section " + std::string(line));
            current = line;
            sec[current];
            continue;
        }
        if (current.empty()) throw std::runtime_error("data before the first section: " + std::string(line));
        sec[current].push_back(line);
    }
    for (auto s : kSections)
        if (!sec.contains(s)) throw std::runtime_error("missing section " + std::string(s));

    Instance inst;
    inst.name = std::move(name);
    if (sec["SECTION_HORIZON"].size() != 1) throw std::runtime_error("SECTION_HORIZON must hold one value");
    inst.horizon = to_int(sec["SECTION_HORIZON"][0], sec["SECTION_HORIZON"][0]);
    if (inst.horizon <= 0) throw std::runtime_error("horizon must be positive");
    const int h = inst.horizon;

    std::vector<std::string_view> follow_lists;
    for (auto line : sec["SECTION_SHIFTS"]) {
        auto f = fields(line, 3);
        if (inst.shift_index(f[0]) >= 0) throw std::runtime_error("duplicate shift: " + std::string(line));
        inst.shifts.push_back(Shift{std::string(f[0]), to_int(f[1], line), {}});
        follow_lists.push_back(f[2]);
    }
    const int nt = inst.num_shifts();
    for (int t = 0; t < nt; ++t) {
        auto& s = inst.shifts[ux(t)];
        s.cannot_follow.assign(ux(nt), false);
        if (follow_lists[ux(t)].empty()) continue;
        for (auto id : split(follow_lists[ux(t)], '|')) {
            if (id.empty()) continue;
            const int u = inst.shift_index(id);
            if (u < 0) throw std::runtime_error("shift " + s.id + " names unknown shift " + std::string(id));
            s.cannot_follow[ux(u)] = true;
        }
    }

    for (auto line : sec["SECTION_STAFF"]) {
        auto f = fields(line, 8);
        Staff s;
        s.id = std::string(f[0]);
        if (inst.staff_index(s.id) >= 0) throw std::runtime_error("duplicate staff: " + std::string(line));
        s.max_shifts.assign(ux(nt), h);
        for (auto item : split(f[1], '|')) {
            const auto eq = item.find('=');
            if (eq == std::string_view::npos) throw std::runtime_error("bad shift limit in line: " + std::string(line));
            const int t = inst.shift_index(trim(item.substr(0, eq)));
            if (t < 0) throw std::runtime_error("staff " + s.id + " limits an unknown shift");
            s.max_shifts[ux(t)] = to_int(trim(item.substr(eq + 1)), line);
        }
        s.max_minutes = to_int(f[2], line);
        s.min_minutes = to_int(f[3], line);
        s.max_consecutive_shifts = to_int(f[4], line);
        s.min_consecutive_shifts = to_int(f[5], line);
        s.min_consecutive_days_off = to_int(f[6], line);
        s.max_weekends = to_int(f[7], line);
        s.day_off.assign(ux(h), false);
        inst.staff.push_back(std::move(s));
    }
    const int ni = inst.num_staff();

    for (auto line : sec["SECTION_DAYS_OFF"]) {
        auto f = split(line, ',');
        const int i = inst.staff_index(f[0]);
        if (i < 0) throw std::runtime_error("days off for unknown staff: " + std::string(line));
        for (std::size_t k = 1; k < f.size(); ++k) {
            if (f[k].empty()) continue;
            const int d = to_int(f[k], line);
            if (d >= 0 && d < h) inst.staff[ux(i)].day_off[ux(d)] = true;  // the checker ignores days outside too
        }
    }

    inst.on_.assign(ux(ni * h), {});
    inst.off_.assign(ux(ni * h), {});
    auto read_requests = [&](std::string_view section, std::vector<std::vector<Request>>& into) {
        for (auto line : sec[section]) {
            auto f = fields(line, 4);
            const int i = inst.staff_index(f[0]);
            const int d = to_int(f[1], line);
            const int t = inst.shift_index(f[2]);
            if (i < 0 || t < 0 || d < 0 || d >= h)
                throw std::runtime_error("request names unknown staff, shift or day: " + std::string(line));
            into[ux(i * h + d)].push_back(Request{t, to_int(f[3], line)});
        }
    };
    read_requests("SECTION_SHIFT_ON_REQUESTS", inst.on_);
    read_requests("SECTION_SHIFT_OFF_REQUESTS", inst.off_);

    inst.cover_.assign(ux(h * nt), Cover{});
    for (auto line : sec["SECTION_COVER"]) {
        auto f = fields(line, 5);
        const int d = to_int(f[0], line);
        const int t = inst.shift_index(f[1]);
        if (t < 0 || d < 0 || d >= h) throw std::runtime_error("cover for unknown shift or day: " + std::string(line));
        inst.cover_[ux(d * nt + t)] = Cover{to_int(f[2], line), to_int(f[3], line), to_int(f[4], line)};
    }

    for (auto line : sec["SECTION_SHIFT_TIMES"]) {
        auto f = fields(line, 3);
        const int t = inst.shift_index(f[0]);
        if (t < 0) throw std::runtime_error("time for unknown shift: " + std::string(line));
        inst.shifts[ux(t)].start = to_int(f[1], line);
        inst.shifts[ux(t)].unpopular = to_int(f[2], line) != 0;
        if (inst.shifts[ux(t)].start < 0 || inst.shifts[ux(t)].start >= 1440)
            throw std::runtime_error("shift start must be in [0, 1440): " + std::string(line));
    }
    for (auto line : sec["SECTION_ONTARIO"]) {
        auto f = fields(line, 2);
        const int value = to_int(f[1], line);
        if (f[0] == "MaxWeeklyMinutes")
            inst.ontario.max_weekly_minutes = value;
        else if (f[0] == "WeeklyRest")
            inst.ontario.weekly_rest = value != 0;
        else if (f[0] == "FullTimeMinutes")
            inst.ontario.full_time_minutes = value;
        else
            throw std::runtime_error("unknown Ontario rule: " + std::string(line));
    }
    if (inst.ontario.weekly_rest)
        for (const auto& s : inst.shifts)
            if (s.start < 0) throw std::runtime_error("WeeklyRest needs a start time for shift " + s.id);
    const int full = inst.ontario.full_time_minutes;
    for (auto& s : inst.staff)
        if (full > 0 && s.max_minutes > 0) s.fairness_coef = (200 * full + s.max_minutes) / (2 * s.max_minutes);

    inst.weekend_of_.assign(ux(h), -1);
    for (int saturday = 5; saturday < h; saturday += 7) {
        inst.weekend_of_[ux(saturday)] = inst.num_weekends_;
        if (saturday + 1 < h) inst.weekend_of_[ux(saturday + 1)] = inst.num_weekends_;
        ++inst.num_weekends_;
    }
    return inst;
}

Instance read_instance(const std::filesystem::path& path) {
    std::ifstream in(path);
    if (!in) throw std::runtime_error("cannot open " + path.string());
    std::stringstream buf;
    buf << in.rdbuf();
    return parse_instance(buf.str(), path.stem().string());
}

}  // namespace roster

#include "roster/scorer.hpp"

#include <algorithm>
#include <climits>
#include <cstdint>
#include <sstream>

namespace roster {
namespace {

std::size_t ux(int k) {
    return static_cast<std::size_t>(k);
}

std::int64_t cover_cost(const Cover& c, int n) {
    return static_cast<std::int64_t>(std::max(0, c.requirement - n)) * c.weight_under +
           static_cast<std::int64_t>(std::max(0, n - c.requirement)) * c.weight_over;
}

// Minutes employee i works in the Monday-Sunday week w, each shift counted on the day it starts.
int week_minutes(const Instance& inst, const Roster& r, int i, int w) {
    int m = 0;
    for (int d = 7 * w; d < std::min(7 * w + 7, inst.horizon); ++d)
        if (const int t = r.get(i, d); t != kOff) m += inst.shifts[ux(t)].minutes;
    return m;
}

// True if employee i has `gap` consecutive minutes off inside [lo, hi), in minutes from the start of the horizon.
// If any such stretch exists, one starts at lo or at the end of a shift, so only those starts are tried.
bool has_gap(const Instance& inst, const Roster& r, int i, int lo, int hi, int gap) {
    if (hi - lo < gap) return false;
    std::array<std::pair<int, int>, 24> iv{};  // shifts that reach into [lo, hi): at most one per day of a 2-week block
    int n = 0;
    const int d0 = std::max(0, lo / 1440 - 1);
    const int d1 = std::min(inst.horizon - 1, (hi - 1) / 1440);
    for (int d = d0; d <= d1; ++d) {
        const int t = r.get(i, d);
        if (t == kOff) continue;
        const int s = 1440 * d + inst.shifts[ux(t)].start;
        const int e = s + inst.shifts[ux(t)].minutes;
        if (e > lo && s < hi) iv[ux(n++)] = {s, e};
    }
    auto free_from = [&](int g) {
        if (g + gap > hi) return false;
        for (int k = 0; k < n; ++k)
            if (iv[ux(k)].first < g + gap && iv[ux(k)].second > g) return false;
        return true;
    };
    if (free_from(lo)) return true;
    for (int k = 0; k < n; ++k)
        if (iv[ux(k)].second >= lo && free_from(iv[ux(k)].second)) return true;
    return false;
}

// 1 if two-week block k (weeks 2k and 2k + 1) misses the weekly rest: 24 hours off in each week, or 48 hours off in
// the block. A last block of one week needs its 24 hours.
int block_rest_violation(const Instance& inst, const Roster& r, int i, int k) {
    constexpr int kWeek = 7 * 1440;
    const int end = inst.horizon * 1440;
    const int lo1 = 2 * k * kWeek;
    const int hi1 = std::min(lo1 + kWeek, end);
    const bool first = has_gap(inst, r, i, lo1, hi1, 1440);
    if (hi1 >= end) return first ? 0 : 1;
    const int hi2 = std::min(hi1 + kWeek, end);
    const bool ok = (first && has_gap(inst, r, i, hi1, hi2, 1440)) || has_gap(inst, r, i, lo1, hi2, 2880);
    return ok ? 0 : 1;
}

int num_blocks(int horizon) {
    const int weeks = (horizon + 6) / 7;
    return (weeks + 1) / 2;
}

// Ontario rules for the weeks holding days [a, b] and the blocks holding days [a, b + 1] (a night shift reaches into
// the next day).
void ontario_terms(const Instance& inst, const Roster& r, int i, int a, int b, Violations& v) {
    if (const int limit = inst.ontario.max_weekly_minutes; limit > 0)
        for (int w = a / 7; w <= b / 7; ++w) v[kWeeklyMinutes] += std::max(0, week_minutes(inst, r, i, w) - limit);
    if (inst.ontario.weekly_rest) {
        const int last = std::min(std::min(b + 1, inst.horizon - 1) / 14, num_blocks(inst.horizon) - 1);
        for (int k = a / 14; k <= last; ++k) v[kWeeklyRest] += block_rest_violation(inst, r, i, k);
    }
}

std::int64_t spread_of(const Instance& inst, const std::vector<int>& unpopular) {
    if (unpopular.empty()) return 0;
    std::int64_t lo = INT64_MAX;
    std::int64_t hi = INT64_MIN;
    for (std::size_t i = 0; i < unpopular.size(); ++i) {
        const std::int64_t f = static_cast<std::int64_t>(inst.staff[i].fairness_coef) * unpopular[i];
        lo = std::min(lo, f);
        hi = std::max(hi, f);
    }
    return hi - lo;
}

bool fairness_active(const Instance& inst) {
    return inst.fairness_weight > 0 && inst.ontario.full_time_minutes > 0;
}

// Run rules over the maximal runs of work/off inside [lo, hi]; lo and hi must be run boundaries.
void run_terms(const Staff& s, const Roster& r, int i, int lo, int hi, Violations& v) {
    const int h = r.horizon();
    int start = lo;
    for (int d = lo + 1; d <= hi + 1; ++d) {
        if (d <= hi && r.works(i, d) == r.works(i, start)) continue;
        const int length = d - start;
        const bool edge = start == 0 || d == h;
        if (r.works(i, start)) {
            v[kMaxRun] += std::max(0, length - s.max_consecutive_shifts);
            if (!edge) v[kMinRun] += std::max(0, s.min_consecutive_shifts - length);
        } else if (!edge) {
            v[kMinDaysOff] += std::max(0, s.min_consecutive_days_off - length);
        }
        start = d;
    }
}

}  // namespace

const char* rule_name(int rule) {
    switch (rule) {
        case kRest:
            return "rest";
        case kMaxShifts:
            return "max_shifts";
        case kMinutes:
            return "minutes";
        case kMaxRun:
            return "max_run";
        case kMinRun:
            return "min_run";
        case kMinDaysOff:
            return "min_days_off";
        case kWeekends:
            return "weekends";
        case kDaysOff:
            return "days_off";
        case kWeeklyMinutes:
            return "weekly_minutes";
        case kWeeklyRest:
            return "weekly_rest";
        default:
            return "?";
    }
}

bool Breakdown::legal() const {
    return std::all_of(violation.begin(), violation.end(), [](std::int64_t x) { return x == 0; });
}

std::string Breakdown::summary() const {
    std::ostringstream out;
    out << "objective " << cost() << " [" << (legal() ? "legal" : "BREAKS RULES") << "]: on requests " << on_requests
        << ", off requests " << off_requests << ", under cover " << under_cover << ", over cover " << over_cover;
    if (fairness != 0 || spread != 0) out << ", fairness " << fairness << " (spread " << spread << ")";
    for (int r = 0; r < kNumRules; ++r)
        if (violation[ux(r)] != 0) out << "\n  " << rule_name(r) << " broken by " << violation[ux(r)];
    return out.str();
}

Weights default_weights() {
    Weights w;
    w.fill(1000);
    w[kMinutes] = 2;        // per minute: about 1000 per missing or extra 8-hour shift
    w[kWeeklyMinutes] = 2;  // likewise
    return w;
}

std::int64_t Delta::weighted(const Weights& w) const {
    std::int64_t out = cost;
    for (std::size_t r = 0; r < violation.size(); ++r) out += w[r] * violation[r];
    return out;
}

int unpopular_shifts(const Instance& inst, const Roster& r, int i) {
    int n = 0;
    for (int d = 0; d < inst.horizon; ++d)
        if (const int t = r.get(i, d); t != kOff && (inst.shifts[ux(t)].unpopular || inst.weekend_of(d) >= 0)) ++n;
    return n;
}

Breakdown evaluate(const Instance& inst, const Roster& r) {
    Breakdown b;
    std::vector<int> unpopular(ux(inst.num_staff()), 0);
    const int h = inst.horizon;
    const int nt = inst.num_shifts();
    for (int i = 0; i < inst.num_staff(); ++i) {
        const Staff& s = inst.staff[ux(i)];
        std::vector<int> count(ux(nt), 0);
        std::vector<bool> weekend(ux(inst.num_weekends()), false);
        int minutes = 0;
        for (int d = 0; d < h; ++d) {
            const int t = r.get(i, d);
            for (const auto& q : inst.on_requests(i, d))
                if (t != q.shift) b.on_requests += q.weight;
            for (const auto& q : inst.off_requests(i, d))
                if (t == q.shift) b.off_requests += q.weight;
            if (t == kOff) continue;
            ++count[ux(t)];
            minutes += inst.shifts[ux(t)].minutes;
            if (inst.weekend_of(d) >= 0) weekend[ux(inst.weekend_of(d))] = true;
            if (s.day_off[ux(d)]) ++b.violation[kDaysOff];
            if (d + 1 < h && r.works(i, d + 1) && inst.shifts[ux(t)].cannot_follow[ux(r.get(i, d + 1))])
                ++b.violation[kRest];
        }
        for (int t = 0; t < nt; ++t) b.violation[kMaxShifts] += std::max(0, count[ux(t)] - s.max_shifts[ux(t)]);
        b.violation[kMinutes] += std::max({0, minutes - s.max_minutes, s.min_minutes - minutes});
        const auto worked = std::count(weekend.begin(), weekend.end(), true);
        b.violation[kWeekends] += std::max<std::int64_t>(0, worked - s.max_weekends);
        run_terms(s, r, i, 0, h - 1, b.violation);
        ontario_terms(inst, r, i, 0, h - 1, b.violation);
        unpopular[ux(i)] = unpopular_shifts(inst, r, i);
    }
    if (fairness_active(inst)) {
        b.spread = spread_of(inst, unpopular);
        b.fairness = inst.fairness_weight * b.spread;
    }
    for (int d = 0; d < h; ++d) {
        for (int t = 0; t < nt; ++t) {
            int n = 0;
            for (int i = 0; i < inst.num_staff(); ++i) n += r.get(i, d) == t ? 1 : 0;
            const Cover& c = inst.cover(d, t);
            b.under_cover += static_cast<std::int64_t>(std::max(0, c.requirement - n)) * c.weight_under;
            b.over_cover += static_cast<std::int64_t>(std::max(0, n - c.requirement)) * c.weight_over;
        }
    }
    return b;
}

// ---------------------------------------------------------------------------------------------------------------
// Evaluator

Evaluator::Evaluator(const Instance& inst, Roster start) : inst_(&inst), roster_(std::move(start)) {
    const int ni = inst.num_staff();
    const int nt = inst.num_shifts();
    const int nw = inst.num_weekends();
    shift_count_.assign(ux(ni * nt), 0);
    minutes_.assign(ux(ni), 0);
    weekend_days_.assign(ux(ni * nw), 0);
    weekends_.assign(ux(ni), 0);
    cover_count_.assign(ux(inst.horizon * nt), 0);
    unpopular_.assign(ux(ni), 0);
    for (int i = 0; i < ni; ++i) {
        unpopular_[ux(i)] = unpopular_shifts(inst, roster_, i);
        for (int d = 0; d < inst.horizon; ++d) {
            const int t = roster_.get(i, d);
            if (t == kOff) continue;
            ++shift_count_[ux(i * nt + t)];
            minutes_[ux(i)] += inst.shifts[ux(t)].minutes;
            ++cover_count_[ux(d * nt + t)];
            const int w = inst.weekend_of(d);
            if (w >= 0 && weekend_days_[ux(i * nw + w)]++ == 0) ++weekends_[ux(i)];
        }
    }
    const Breakdown b = evaluate(inst, roster_);
    cost_ = b.cost();
    spread_ = b.spread;
    violation_ = b.violation;
}

bool Evaluator::fairness_on() const {
    return fairness_active(*inst_);
}

std::int64_t Evaluator::scaled_unpopular(int i) const {
    return static_cast<std::int64_t>(inst_->staff[ux(i)].fairness_coef) * unpopular_[ux(i)];
}

bool Evaluator::unpopular(int d, int value) const {
    return value != kOff && (inst_->shifts[ux(value)].unpopular || inst_->weekend_of(d) >= 0);
}

// Spread with employees first and second (-1 for none) at the given unpopular counts and everyone else as now.
std::int64_t Evaluator::spread_with(int first, int u_first, int second, int u_second) const {
    std::int64_t lo = INT64_MAX;
    std::int64_t hi = INT64_MIN;
    for (int i = 0; i < inst_->num_staff(); ++i) {
        const int u = i == first ? u_first : i == second ? u_second : unpopular_[ux(i)];
        const std::int64_t f = static_cast<std::int64_t>(inst_->staff[ux(i)].fairness_coef) * u;
        lo = std::min(lo, f);
        hi = std::max(hi, f);
    }
    return inst_->num_staff() == 0 ? 0 : hi - lo;
}

bool Evaluator::legal() const {
    return std::all_of(violation_.begin(), violation_.end(), [](std::int64_t x) { return x == 0; });
}

std::int64_t Evaluator::weighted(const Weights& w) const {
    std::int64_t out = cost_;
    for (std::size_t r = 0; r < violation_.size(); ++r) out += w[r] * violation_[r];
    return out;
}

bool Evaluator::is_null(const Move& m) const {
    switch (m.kind) {
        case Move::kChange:
            return roster_.get(m.i, m.day) == m.shift;
        case Move::kPair:
            return roster_.get(m.i, m.day) == m.shift && roster_.get(m.i, m.day2) == m.shift2;
        case Move::kSwap:
            return m.i == m.j || roster_.get(m.i, m.day) == roster_.get(m.j, m.day);
        case Move::kBlockSwap:
            if (m.i == m.j) return true;
            for (int d = m.day; d < m.day + m.length; ++d)
                if (roster_.get(m.i, d) != roster_.get(m.j, d)) return false;
            return true;
    }
    return true;
}

void Evaluator::collect(const Move& m, std::vector<Cell>& cells) const {
    cells.clear();
    switch (m.kind) {
        case Move::kChange:
            cells.push_back({m.i, m.day, m.shift});
            break;
        case Move::kPair:
            cells.push_back({m.i, m.day, m.shift});
            cells.push_back({m.i, m.day2, m.shift2});
            break;
        case Move::kSwap:
        case Move::kBlockSwap: {
            const int last = std::min(m.day + m.length, inst_->horizon);
            for (int d = m.day; d < last; ++d) {
                cells.push_back({m.i, d, roster_.get(m.j, d)});
                cells.push_back({m.j, d, roster_.get(m.i, d)});
            }
            break;
        }
    }
}

// Terms of employee i that depend only on days near [a, b]: requests and days off inside [a, b], rest between
// consecutive days from a - 1 to b + 1, and every run that overlaps [a - 1, b + 1].
Evaluator::Local Evaluator::window_terms(int i, int a, int b) const {
    Local out;
    const Staff& s = inst_->staff[ux(i)];
    const int h = inst_->horizon;
    for (int d = a; d <= b; ++d) {
        const int t = roster_.get(i, d);
        for (const auto& q : inst_->on_requests(i, d))
            if (t != q.shift) out.requests += q.weight;
        for (const auto& q : inst_->off_requests(i, d))
            if (t == q.shift) out.requests += q.weight;
        if (t != kOff && s.day_off[ux(d)]) ++out.violation[kDaysOff];
    }
    for (int d = std::max(a - 1, 0); d <= std::min(b, h - 2); ++d) {
        const int t = roster_.get(i, d);
        const int u = roster_.get(i, d + 1);
        if (t != kOff && u != kOff && inst_->shifts[ux(t)].cannot_follow[ux(u)]) ++out.violation[kRest];
    }
    // Runs: from the start of the run holding day a - 1 to the end of the run holding day b + 1. Days outside
    // [a, b] do not change, so these are run boundaries both before and after the move.
    int lo = 0;
    if (a > 0) {
        lo = a - 1;
        while (lo > 0 && roster_.works(i, lo - 1) == roster_.works(i, a - 1)) --lo;
    }
    int hi = h - 1;
    if (b < h - 1) {
        hi = b + 1;
        while (hi < h - 1 && roster_.works(i, hi + 1) == roster_.works(i, b + 1)) ++hi;
    }
    run_terms(s, roster_, i, lo, hi, out.violation);
    ontario_terms(*inst_, roster_, i, a, b, out.violation);
    return out;
}

// Terms of employee i that depend on totals (shift counts, minutes, weekends), before or after the cells change.
Evaluator::Local Evaluator::total_terms(int i, const std::vector<Cell>& cells, bool after) const {
    Local out;
    const Staff& s = inst_->staff[ux(i)];
    const int nt = inst_->num_shifts();
    const int nw = inst_->num_weekends();
    int minutes = minutes_[ux(i)];
    int weekends = weekends_[ux(i)];
    // Shift types and weekends this move touches, with their changed counts. Most moves touch a few days, so a short
    // list searched in order beats a lookup table.
    auto& types = types_scratch_;   // (type, new count)
    auto& wks = weekends_scratch_;  // (weekend, new days worked)
    types.clear();
    wks.clear();
    auto bump_type = [&](int t, int by) {
        for (auto& e : types)
            if (e.first == t) {
                e.second += by;
                return;
            }
        types.emplace_back(t, shift_count_[ux(i * nt + t)] + by);
    };
    auto bump_weekend = [&](int w, int by) {
        for (auto& e : wks)
            if (e.first == w) {
                e.second += by;
                return;
            }
        wks.emplace_back(w, weekend_days_[ux(i * nw + w)] + by);
    };
    for (const auto& c : cells) {
        if (c.i != i) continue;
        const int old = roster_.get(i, c.d);
        if (old == c.value) continue;
        if (old != kOff) {
            bump_type(old, after ? -1 : 0);
            if (after) minutes -= inst_->shifts[ux(old)].minutes;
        }
        if (c.value != kOff) {
            bump_type(c.value, after ? 1 : 0);
            if (after) minutes += inst_->shifts[ux(c.value)].minutes;
        }
        const int w = inst_->weekend_of(c.d);
        if (w >= 0 && (old == kOff) != (c.value == kOff)) bump_weekend(w, after ? (old == kOff ? 1 : -1) : 0);
    }
    for (const auto& [t, count] : types) out.violation[kMaxShifts] += std::max(0, count - s.max_shifts[ux(t)]);
    out.violation[kMinutes] = std::max({0, minutes - s.max_minutes, s.min_minutes - minutes});
    if (after)
        for (const auto& [w, days] : wks) {
            const bool was = weekend_days_[ux(i * nw + w)] > 0;
            const bool is = days > 0;
            weekends += (is ? 1 : 0) - (was ? 1 : 0);
        }
    out.violation[kWeekends] = std::max(0, weekends - s.max_weekends);
    return out;
}

std::int64_t Evaluator::employee_violation(int i) const {
    static const std::vector<Cell> kNone;
    const Local w = window_terms(i, 0, inst_->horizon - 1);
    const Local t = total_terms(i, kNone, false);
    // total_terms only counts shift types a move touches, so the shift-type limits are added here.
    const Staff& s = inst_->staff[ux(i)];
    const int nt = inst_->num_shifts();
    std::int64_t sum = 0;
    for (int k = 0; k < nt; ++k) sum += std::max(0, shift_count_[ux(i * nt + k)] - s.max_shifts[ux(k)]);
    for (std::size_t r = 0; r < w.violation.size(); ++r)
        if (r != kMaxShifts) sum += w.violation[r] + t.violation[r];
    return sum;
}

Delta Evaluator::delta(const Move& m) {
    collect(m, cells_);
    const bool one_employee = m.kind == Move::kChange || m.kind == Move::kPair;
    const int b = m.kind == Move::kChange ? m.day
                  : m.kind == Move::kPair ? m.day2
                                          : std::min(m.day + m.length, inst_->horizon) - 1;
    return delta_cells(m.i, one_employee ? -1 : m.j, m.day, b);
}

// Scores cells_ (the changes of one move) for employees first and second (-1 for none), whose changed days all lie
// in [a, b].
Delta Evaluator::delta_cells(int first, int second, int a, int b) {
    Delta out;
    const int nt = inst_->num_shifts();
    // Cover: only changes to one employee move people between (day, shift) cells; swaps keep every count. Cells of
    // one employee are on different days, so each can be scored on its own.
    if (second < 0) {
        for (const auto& cell : cells_) {
            const int old = roster_.get(cell.i, cell.d);
            if (old == cell.value) continue;
            if (old != kOff) {
                const Cover& c = inst_->cover(cell.d, old);
                const int n = cover_count_[ux(cell.d * nt + old)];
                out.cost += cover_cost(c, n - 1) - cover_cost(c, n);
            }
            if (cell.value != kOff) {
                const Cover& c = inst_->cover(cell.d, cell.value);
                const int n = cover_count_[ux(cell.d * nt + cell.value)];
                out.cost += cover_cost(c, n + 1) - cover_cost(c, n);
            }
        }
    }

    // Fairness: the move changes the unpopular counts of first and second, and the spread is over everyone.
    if (fairness_on()) {
        int u1 = first >= 0 ? unpopular_[ux(first)] : 0;
        int u2 = second >= 0 ? unpopular_[ux(second)] : 0;
        for (const auto& cell : cells_) {
            const int change =
                (unpopular(cell.d, cell.value) ? 1 : 0) - (unpopular(cell.d, roster_.get(cell.i, cell.d)) ? 1 : 0);
            if (cell.i == first)
                u1 += change;
            else if (cell.i == second)
                u2 += change;
        }
        out.cost += inst_->fairness_weight * (spread_with(first, u1, second, u2) - spread_);
        auto square = [&](int i, int u) {
            const std::int64_t f = static_cast<std::int64_t>(inst_->staff[ux(i)].fairness_coef) * u;
            return f * f;
        };
        std::int64_t change = 0;
        if (first >= 0) change += square(first, u1) - square(first, unpopular_[ux(first)]);
        if (second >= 0) change += square(second, u2) - square(second, unpopular_[ux(second)]);
        out.guide = inst_->fairness_weight * change / kFairnessGuideScale;
    }

    auto add = [&](const Local& x, int sign) {
        out.cost += sign * x.requests;
        for (std::size_t r = 0; r < out.violation.size(); ++r) out.violation[r] += sign * x.violation[r];
    };
    for (int e : {first, second}) {
        if (e < 0) continue;
        add(window_terms(e, a, b), -1);
        add(total_terms(e, cells_, false), -1);
        add(total_terms(e, cells_, true), +1);
    }
    undo_.clear();
    for (const auto& c : cells_) {
        undo_.push_back({c.i, c.d, roster_.get(c.i, c.d)});
        roster_.set(c.i, c.d, c.value);
    }
    for (int e : {first, second})
        if (e >= 0) add(window_terms(e, a, b), +1);
    for (const auto& c : undo_) roster_.set(c.i, c.d, c.value);
    return out;
}

bool Evaluator::row_cells(int i, const std::vector<int>& row, int& a, int& b) {
    cells_.clear();
    a = -1;
    b = -1;
    for (int d = 0; d < inst_->horizon; ++d) {
        if (roster_.get(i, d) == row[ux(d)]) continue;
        cells_.push_back({i, d, row[ux(d)]});
        if (a < 0) a = d;
        b = d;
    }
    return a >= 0;
}

Delta Evaluator::delta_row(int i, const std::vector<int>& row) {
    int a = 0;
    int b = 0;
    if (!row_cells(i, row, a, b)) return {};
    return delta_cells(i, -1, a, b);
}

Delta Evaluator::apply_row(int i, const std::vector<int>& row) {
    int a = 0;
    int b = 0;
    if (!row_cells(i, row, a, b)) return {};
    const Delta d = delta_cells(i, -1, a, b);
    row_cells(i, row, a, b);
    commit(cells_);
    cost_ += d.cost;
    for (std::size_t r = 0; r < violation_.size(); ++r) violation_[r] += d.violation[r];
    return d;
}

void Evaluator::commit(const std::vector<Cell>& cells) {
    const int nt = inst_->num_shifts();
    const int nw = inst_->num_weekends();
    for (const auto& c : cells) {
        const int old = roster_.get(c.i, c.d);
        if (old == c.value) continue;
        const int w = inst_->weekend_of(c.d);
        if (old != kOff) {
            --shift_count_[ux(c.i * nt + old)];
            minutes_[ux(c.i)] -= inst_->shifts[ux(old)].minutes;
            --cover_count_[ux(c.d * nt + old)];
            if (w >= 0 && --weekend_days_[ux(c.i * nw + w)] == 0) --weekends_[ux(c.i)];
        }
        if (c.value != kOff) {
            ++shift_count_[ux(c.i * nt + c.value)];
            minutes_[ux(c.i)] += inst_->shifts[ux(c.value)].minutes;
            ++cover_count_[ux(c.d * nt + c.value)];
            if (w >= 0 && weekend_days_[ux(c.i * nw + w)]++ == 0) ++weekends_[ux(c.i)];
        }
        unpopular_[ux(c.i)] += (unpopular(c.d, c.value) ? 1 : 0) - (unpopular(c.d, old) ? 1 : 0);
        roster_.set(c.i, c.d, c.value);
    }
    if (fairness_on()) spread_ = spread_with(-1, 0, -1, 0);
}

Delta Evaluator::apply(const Move& m) {
    const Delta d = delta(m);
    collect(m, cells_);
    commit(cells_);
    cost_ += d.cost;
    for (std::size_t r = 0; r < violation_.size(); ++r) violation_[r] += d.violation[r];
    return d;
}

}  // namespace roster

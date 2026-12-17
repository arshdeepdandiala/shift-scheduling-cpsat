#include "roster/scorer.hpp"

#include <algorithm>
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
    for (int r = 0; r < kNumRules; ++r)
        if (violation[ux(r)] != 0) out << "\n  " << rule_name(r) << " broken by " << violation[ux(r)];
    return out.str();
}

Weights default_weights() {
    Weights w;
    w.fill(1000);
    w[kMinutes] = 2;  // per minute: about 1000 per missing or extra 8-hour shift
    return w;
}

std::int64_t Delta::weighted(const Weights& w) const {
    std::int64_t out = cost;
    for (std::size_t r = 0; r < violation.size(); ++r) out += w[r] * violation[r];
    return out;
}

Breakdown evaluate(const Instance& inst, const Roster& r) {
    Breakdown b;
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
    for (int i = 0; i < ni; ++i) {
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
    violation_ = b.violation;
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
    // Shift types and weekends this move touches, with their changed counts. Moves touch at most 7 days.
    std::array<std::pair<int, int>, 32> types{};  // (type, new count)
    std::size_t n_types = 0;
    std::array<std::pair<int, int>, 8> wks{};  // (weekend, new days worked)
    std::size_t n_wks = 0;
    auto bump_type = [&](int t, int by) {
        for (std::size_t k = 0; k < n_types; ++k)
            if (types[k].first == t) {
                types[k].second += by;
                return;
            }
        types[n_types++] = {t, shift_count_[ux(i * nt + t)] + by};
    };
    auto bump_weekend = [&](int w, int by) {
        for (std::size_t k = 0; k < n_wks; ++k)
            if (wks[k].first == w) {
                wks[k].second += by;
                return;
            }
        wks[n_wks++] = {w, weekend_days_[ux(i * nw + w)] + by};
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
    for (std::size_t k = 0; k < n_types; ++k)
        out.violation[kMaxShifts] += std::max(0, types[k].second - s.max_shifts[ux(types[k].first)]);
    out.violation[kMinutes] = std::max({0, minutes - s.max_minutes, s.min_minutes - minutes});
    if (after)
        for (std::size_t k = 0; k < n_wks; ++k) {
            const bool was = weekend_days_[ux(i * nw + wks[k].first)] > 0;
            const bool is = wks[k].second > 0;
            weekends += (is ? 1 : 0) - (was ? 1 : 0);
        }
    out.violation[kWeekends] = std::max(0, weekends - s.max_weekends);
    return out;
}

Delta Evaluator::delta(const Move& m) {
    Delta out;
    collect(m, cells_);
    const int nt = inst_->num_shifts();
    const int a = m.day;
    const int b = std::min(m.day + (m.kind == Move::kChange ? 1 : m.length), inst_->horizon) - 1;
    const int first = m.i;
    const int second = m.kind == Move::kChange ? -1 : m.j;

    // Cover: only a change moves people between (day, shift) cells; swaps keep every count.
    if (m.kind == Move::kChange) {
        const int old = roster_.get(m.i, m.day);
        if (old != m.shift) {
            if (old != kOff) {
                const Cover& c = inst_->cover(m.day, old);
                const int n = cover_count_[ux(m.day * nt + old)];
                out.cost += cover_cost(c, n - 1) - cover_cost(c, n);
            }
            if (m.shift != kOff) {
                const Cover& c = inst_->cover(m.day, m.shift);
                const int n = cover_count_[ux(m.day * nt + m.shift)];
                out.cost += cover_cost(c, n + 1) - cover_cost(c, n);
            }
        }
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
        roster_.set(c.i, c.d, c.value);
    }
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

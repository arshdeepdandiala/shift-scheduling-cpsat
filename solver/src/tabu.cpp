#include "roster/tabu.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <utility>

#include "roster/replan.hpp"
#include "roster/search_util.hpp"

namespace roster {
namespace {

std::size_t ux(int k) {
    return static_cast<std::size_t>(k);
}

// Walk transitions that take about as long as scoring one move (about 9 ns against 250 ns on the benchmark).
constexpr double kMoveWork = 25.0;

bool legal_after(const Evaluator& ev, const Delta& d) {
    for (int r = 0; r < kNumRules; ++r)
        if (ev.violation()[ux(r)] + d.violation[ux(r)] != 0) return false;
    return true;
}

class Tabu {
public:
    Tabu(const Instance& inst, const Roster& start, const TabuOptions& opt)
        : inst_(inst),
          opt_(opt),
          rng_(opt.base.seed),
          ev_(inst, start),
          planner_(inst),
          by_value_(opt.tabu_attribute == TabuOptions::Attribute::kValue),
          values_(inst.num_shifts() + 1),
          tabu_until_(ux(inst.num_staff() * inst.horizon * (by_value_ ? values_ : 1)), 0) {
        const int n = inst.num_staff();
        tenure_lo_ = opt.tenure_add + static_cast<int>(std::lround(opt.tenure_min * n));
        tenure_hi_ = std::max(tenure_lo_, opt.tenure_add + static_cast<int>(std::lround(opt.tenure_max * n)));
        for (int r = 0; r < kNumRules; ++r) {
            start_weight_[ux(r)] = static_cast<double>(opt.base.weights[ux(r)]);
            lambda_[ux(r)] = start_weight_[ux(r)];
        }
        refresh_weights();
        best_any_ = ev_.roster();
        best_any_score_ = ev_.weighted(opt.base.weights);
        if (ev_.legal()) record_best();
    }

    TabuResult run() {
        const int n = inst_.num_staff();
        if (n < 2) return finish();  // nothing to swap; the start roster is the answer
        std::int64_t stall = 0;
        while (clock_.seconds() < opt_.base.time_limit &&
               (opt_.base.max_moves < 0 || res_.iterations < opt_.base.max_moves)) {
            ++res_.iterations;
            pick_focus_days();
            if (step()) ++res_.moves;
            // Re-plans run whenever they have used less than their share of the work so far, so their cost (which
            // grows with the horizon) never crowds out the tabu moves. Work is counted, not timed, so a run with a
            // move limit is the same for a seed on any machine: one scored move counts as kMoveWork walk transitions,
            // about their ratio in time.
            if (opt_.replans && opt_.replan_share > 0.0) {
                const double moves_work = static_cast<double>(res_.evaluations) * kMoveWork;
                const double replan_work = static_cast<double>(planner_.work());
                if (replan_work * (1.0 - opt_.replan_share) <= opt_.replan_share * moves_work) replan();
            }
            if (opt_.chains && opt_.chain_period > 0 && res_.iterations % opt_.chain_period == 0) chain();
            if (ev_.legal() && (!have_best_ || ev_.cost() < best_cost_)) {
                record_best();
                stall = 0;
            } else {
                ++stall;
                if (!have_best_) {
                    const auto score = ev_.weighted(opt_.base.weights);
                    if (score < best_any_score_) {
                        best_any_ = ev_.roster();
                        best_any_score_ = score;
                        stall = 0;
                    }
                }
            }
            if (opt_.adaptive_penalties && res_.iterations % opt_.penalty_period == 0) adapt_penalties();
            if (opt_.restarts && stall >= opt_.stall_limit) {
                restart();
                stall = 0;
            }
        }
        return finish();
    }

private:
    // Scores the candidate list and makes the best allowed move. Returns false if every candidate was tabu or null.
    bool step() {
        Move best_move;
        std::int64_t best_value = std::numeric_limits<std::int64_t>::max();
        bool found = false;
        for (int c = 0; c < opt_.candidates; ++c) {
            const Move m = candidate();
            if (ev_.is_null(m)) continue;
            const Delta d = ev_.delta(m);
            ++res_.evaluations;
            const std::int64_t value = d.weighted(weights_) + (opt_.fairness_guide ? d.guide : 0);
            if (value >= best_value) continue;
            if (is_tabu(m)) {
                const bool new_best = legal_after(ev_, d) && (!have_best_ || ev_.cost() + d.cost < best_cost_);
                if (!new_best) continue;  // aspiration: a tabu move is allowed only if it gives a new best roster
            }
            best_value = value;
            best_move = m;
            found = true;
        }
        if (!found) return false;
        make_tabu(best_move);  // before the move, while the old values are still in the roster
        ev_.apply(best_move);
        return true;
    }

    Move candidate() {
        const int n = inst_.num_staff();
        const int h = inst_.horizon;
        const double u = rng_.unit();
        const int i = rng_.below(n);
        int j = rng_.below(n - 1);
        if (j >= i) ++j;
        const int focus = focus_[ux(rng_.below(static_cast<int>(focus_.size())))];
        if (!bad_.empty() && rng_.unit() < opt_.share_repair) return repair_move();
        if (opt_.fairness_moves && ev_.fairness_on() && rng_.unit() < opt_.share_fair) return fair_move();
        if (u < opt_.share_change) {
            const int d = rng_.unit() < 0.5 ? focus : rng_.below(h);
            return Move::change(i, d, rng_.between(-1, inst_.num_shifts() - 1));
        }
        if (u < opt_.share_change + opt_.share_pair && opt_.pair_moves && h > 1) return cover_move();
        if (u < opt_.share_change + opt_.share_pair + opt_.share_swap || !opt_.block_moves || h < 2)
            return Move::swap(i, j, focus);
        const int len = rng_.between(2, std::min(7, h));
        const int first = std::clamp(focus - rng_.below(len), 0, h - len);
        return Move::block_swap(i, j, first, len);
    }

    // N4: moves a shift of one employee to another day within a week, to fill a shift that is short or to empty one
    // that is over. The employee's minutes and shift counts stay the same, which a single change cannot manage.
    Move cover_move() {
        const int n = inst_.num_staff();
        const bool fill = !short_.empty() && (over_.empty() || rng_.unit() < 0.7);
        if (!fill && over_.empty()) return random_pair();
        const auto [d, t] = fill ? short_[ux(rng_.below(static_cast<int>(short_.size())))]
                                 : over_[ux(rng_.below(static_cast<int>(over_.size())))];
        const int i0 = rng_.below(n);
        for (int k = 0; k < n; ++k) {  // first employee from a random start who can give or take the shift
            const int i = (i0 + k) % n;
            const int now = ev_.roster().get(i, d);
            if (fill ? now == t : now != t) continue;
            if (fill && inst_.staff[ux(i)].max_shifts[ux(t)] == 0) continue;  // never allowed this shift type
            if (fill && now != kOff) return Move::change(i, d, t);  // a change of shift type keeps the day worked
            // Another day nearby to balance it: a day worked (to give up) when filling, a day off when emptying.
            const int other = nearby_day(i, d, /*working=*/fill);
            if (other < 0) return Move::change(i, d, fill ? t : kOff);
            if (fill) return Move::pair(i, d, t, other, kOff);
            return Move::pair(i, d, kOff, other, best_shift_on(other, t));
        }
        return random_pair();
    }

    // Fairness: a swap on one day between an employee near the top of the scaled unpopular count and one near the
    // bottom, on a day the first works an unpopular shift and the second does not. A swap on one day keeps every
    // cover count the same. The top and bottom are drawn from the three highest and three lowest, so ties at the top
    // (the usual case) are all reached.
    Move fair_move() {
        const int n = inst_.num_staff();
        const int h = inst_.horizon;
        std::vector<int> order(ux(n));
        for (int i = 0; i < n; ++i) order[ux(i)] = i;
        std::sort(order.begin(), order.end(),
                  [&](int a, int b) { return ev_.scaled_unpopular(a) > ev_.scaled_unpopular(b); });
        const int pool = std::min(3, n / 2);
        const int i = order[ux(rng_.below(pool))];
        const int j = order[ux(n - 1 - rng_.below(pool))];
        const int d0 = rng_.below(h);
        for (int k = 0; k < h; ++k) {
            const int d = (d0 + k) % h;
            const int mine = ev_.roster().get(i, d);
            const int theirs = ev_.roster().get(j, d);
            if (mine != kOff && ev_.unpopular(d, mine) && !(theirs != kOff && ev_.unpopular(d, theirs)))
                return Move::swap(i, j, d);
        }
        return Move::swap(i, j, d0);
    }

    // A move on an employee who breaks a rule: a change, a pair or a swap with someone else, on a random day.
    Move repair_move() {
        const int n = inst_.num_staff();
        const int h = inst_.horizon;
        const int i = bad_[ux(rng_.below(static_cast<int>(bad_.size())))];
        const int d = rng_.below(h);
        const double u = rng_.unit();
        if (u < 0.4 || h < 2) return Move::change(i, d, rng_.between(-1, inst_.num_shifts() - 1));
        if (u < 0.7) {
            int d2 = std::clamp(d + rng_.between(-7, 7), 0, h - 1);
            if (d2 == d) d2 = d > 0 ? d - 1 : 1;
            return Move::pair(i, d, ev_.roster().get(i, d2), d2, ev_.roster().get(i, d));
        }
        int j = rng_.below(n - 1);
        if (j >= i) ++j;
        return Move::swap(i, j, d);
    }

    Move random_pair() {
        const int h = inst_.horizon;
        const int i = rng_.below(inst_.num_staff());
        const int d1 = rng_.below(h);
        int d2 = std::clamp(d1 + rng_.between(-7, 7), 0, h - 1);
        if (d2 == d1) d2 = d1 > 0 ? d1 - 1 : 1;
        return Move::pair(i, d1, ev_.roster().get(i, d2), d2, ev_.roster().get(i, d1));
    }

    // A random day within 7 of d on which employee i works (working) or is off (!working); -1 if there is none.
    int nearby_day(int i, int d, bool working) {
        const int h = inst_.horizon;
        const int lo = std::max(0, d - 7);
        const int hi = std::min(h - 1, d + 7);
        const int span = hi - lo + 1;
        const int start = rng_.below(span);
        for (int k = 0; k < span; ++k) {
            const int e = lo + (start + k) % span;
            if (e != d && ev_.roster().works(i, e) == working) return e;
        }
        return -1;
    }

    // The shift on day d that is shortest of people, or the given shift if none is short.
    int best_shift_on(int d, int fallback) const {
        int best = fallback;
        int most = 0;
        for (int t = 0; t < inst_.num_shifts(); ++t) {
            const int missing = inst_.cover(d, t).requirement - ev_.cover_count(d, t);
            if (missing > most) {
                most = missing;
                best = t;
            }
        }
        return best;
    }

    // Half of the focus days are days with a cover shortfall, when there are any; the rest are random.
    void pick_focus_days() {
        const int h = inst_.horizon;
        const int nt = inst_.num_shifts();
        short_days_.clear();
        short_.clear();
        over_.clear();
        for (int d = 0; d < h; ++d) {
            bool day_short = false;
            for (int t = 0; t < nt; ++t) {
                const int have = ev_.cover_count(d, t);
                const int need = inst_.cover(d, t).requirement;
                if (have < need) {
                    short_.push_back({d, t});
                    day_short = true;
                } else if (have > need) {
                    over_.push_back({d, t});
                }
            }
            if (day_short) short_days_.push_back(d);
        }
        bad_.clear();
        if (!ev_.legal())
            for (int i = 0; i < inst_.num_staff(); ++i)
                if (ev_.employee_violation(i) > 0) bad_.push_back(i);
        focus_.clear();
        for (int k = 0; k < opt_.focus_days; ++k) {
            const bool shortfall = !short_days_.empty() && rng_.unit() < 0.5;
            focus_.push_back(shortfall ? short_days_[ux(rng_.below(static_cast<int>(short_days_.size())))]
                                       : rng_.below(h));
        }
    }

    // N5: ruin and recreate. Clears the rows of k employees (one who breaks a rule first, if any), then re-plans them
    // one at a time in random order, each seeing the cover the others left. The new rows are kept if together they
    // lower the penalised score; otherwise the old rows go back.
    void replan() {
        const int n = inst_.num_staff();
        const int h = inst_.horizon;
        const int k = std::min(n, rng_.between(1, std::max(1, opt_.replan_staff)));
        picked_.clear();
        picked_.push_back(bad_.empty() ? rng_.below(n) : bad_[ux(rng_.below(static_cast<int>(bad_.size())))]);
        while (static_cast<int>(picked_.size()) < k) {
            const int e = rng_.below(n);
            if (std::find(picked_.begin(), picked_.end(), e) == picked_.end()) picked_.push_back(e);
        }
        saved_.resize(picked_.size());
        const std::vector<int> off(ux(h), kOff);
        std::int64_t total = 0;
        for (std::size_t a = 0; a < picked_.size(); ++a) {
            const int e = picked_[a];
            saved_[a].resize(ux(h));
            for (int d = 0; d < h; ++d) saved_[a][ux(d)] = ev_.roster().get(e, d);
            total += ev_.apply_row(e, off).weighted(weights_);
        }
        bool complete = true;
        for (const int e : picked_) {
            const ReplanResult r = planner_.best_row(ev_, e);
            if (!r.found) {
                complete = false;
                break;
            }
            total += ev_.apply_row(e, r.row).weighted(weights_);
        }
        if (!complete || total >= 0) {
            for (std::size_t a = 0; a < picked_.size(); ++a) ev_.apply_row(picked_[a], saved_[a]);
            return;
        }
        const auto until = res_.iterations + rng_.between(tenure_lo_, tenure_hi_);
        for (std::size_t a = 0; a < picked_.size(); ++a)
            for (int d = 0; d < h; ++d)
                if (ev_.roster().get(picked_[a], d) != saved_[a][ux(d)]) forbid(picked_[a], d, saved_[a][ux(d)], until);
        ++res_.replans;
    }

    // N6: ejection chain. Starts from a (day, shift) that is short of people. One link has an employee who is not
    // on that shift take it, in one of three ways: alone; giving up one other shift in the horizon (keeping their
    // minutes and shift counts); or, when the day is in a weekend, giving up every shift of one other weekend they
    // work (keeping their weekend count). Any shift given up that is now short, including the shift the employee
    // had on the day itself, joins the list of open shifts, and the next link takes one of them; at most
    // chain_depth links, no employee twice. Each link is the best by penalised score over every employee and every
    // way. From a legal roster every link must keep it legal. The chain is kept if together the links lower the
    // penalised score; otherwise the old rows go back. This reaches rosters where every employee near the open
    // shift is at a limit (minutes, weekends, rest), so filling it needs work to move along several people.
    void chain() {
        if (short_.empty()) return;
        const int n = inst_.num_staff();
        const int h = inst_.horizon;
        open_.assign(1, short_[ux(rng_.below(static_cast<int>(short_.size())))]);
        picked_.clear();
        saved_.clear();
        std::int64_t total = 0;
        // The rule penalties are low while the roster is legal, and would otherwise let a chain buy cover with a
        // broken rule.
        const bool keep_legal = ev_.legal();
        std::vector<int> row(ux(h));
        std::vector<int> best_row(ux(h));
        for (int depth = 0; depth < opt_.chain_depth && !open_.empty(); ++depth) {
            const auto [d, t] = open_.back();
            open_.pop_back();
            if (ev_.cover_count(d, t) >= inst_.cover(d, t).requirement) continue;  // filled by an earlier link
            int best_e = -1;
            std::int64_t best_value = std::numeric_limits<std::int64_t>::max();
            const int e0 = rng_.below(n);
            for (int k = 0; k < n; ++k) {
                const int e = (e0 + k) % n;
                if (ev_.roster().get(e, d) == t || inst_.staff[ux(e)].max_shifts[ux(t)] == 0) continue;
                if (std::find(picked_.begin(), picked_.end(), e) != picked_.end()) continue;
                for (int x = 0; x < h; ++x) row[ux(x)] = ev_.roster().get(e, x);
                row[ux(d)] = t;
                auto consider = [&]() {
                    const Delta delta = ev_.delta_row(e, row);
                    ++res_.evaluations;
                    if (keep_legal && !legal_after(ev_, delta)) return;
                    const std::int64_t value = delta.weighted(weights_);
                    if (value < best_value) {
                        best_value = value;
                        best_e = e;
                        best_row = row;
                    }
                };
                consider();
                for (int d2 = 0; d2 < h; ++d2) {
                    if (d2 == d || row[ux(d2)] == kOff) continue;
                    const int keep = row[ux(d2)];
                    row[ux(d2)] = kOff;
                    consider();
                    row[ux(d2)] = keep;
                }
                const int w = inst_.weekend_of(d);
                if (w < 0) continue;
                for (int w2 = 0; w2 < inst_.num_weekends(); ++w2) {
                    if (w2 == w) continue;
                    bool works = false;
                    for (int x = 0; x < h; ++x)
                        if (inst_.weekend_of(x) == w2 && row[ux(x)] != kOff) works = true;
                    if (!works) continue;
                    const std::vector<int> before = row;
                    for (int x = 0; x < h; ++x)
                        if (inst_.weekend_of(x) == w2) row[ux(x)] = kOff;
                    consider();
                    row = before;
                }
            }
            if (best_e < 0) break;
            picked_.push_back(best_e);
            saved_.emplace_back(ux(h));
            for (int x = 0; x < h; ++x) saved_.back()[ux(x)] = ev_.roster().get(best_e, x);
            total += ev_.apply_row(best_e, best_row).weighted(weights_);
            for (int x = 0; x < h; ++x) {
                const int was = saved_.back()[ux(x)];
                if (was != kOff && best_row[ux(x)] != was && ev_.cover_count(x, was) < inst_.cover(x, was).requirement)
                    open_.push_back({x, was});
            }
        }
        if (total >= 0) {
            for (std::size_t a = picked_.size(); a-- > 0;) ev_.apply_row(picked_[a], saved_[a]);
            return;
        }
        const auto until = res_.iterations + rng_.between(tenure_lo_, tenure_hi_);
        for (std::size_t a = 0; a < picked_.size(); ++a)
            for (int x = 0; x < h; ++x)
                if (ev_.roster().get(picked_[a], x) != saved_[a][ux(x)]) forbid(picked_[a], x, saved_[a][ux(x)], until);
        ++res_.chains;
    }

    // Before a restart: ejection chains from the best roster on each short shift in turn, until a full pass finds no
    // better legal roster (or chain_polish passes). The tabu walk spends most of its time away from the best roster,
    // so chains made from the walk alone rarely start from where they would help most.
    void polish() {
        for (int pass = 0; pass < opt_.chain_polish; ++pass) {
            pick_focus_days();
            if (short_.empty()) return;
            const std::int64_t before = ev_.cost();
            const auto slots = short_;
            for (const auto& slot : slots) {
                short_.assign(1, slot);
                chain();
            }
            if (ev_.legal() && ev_.cost() < best_cost_) record_best();
            if (ev_.cost() >= before) return;
        }
    }

    // Index of the memory for employee i, day d and value v (a shift type or kOff). With the cell attribute the value
    // is ignored, so there is one entry per cell.
    std::size_t slot(int i, int d, int v) const {
        const auto cell = ux(i * inst_.horizon + d);
        return by_value_ ? cell * ux(values_) + ux(v + 1) : cell;
    }

    // True if setting cell (i, d) to v is tabu.
    bool blocked(int i, int d, int v) const { return tabu_until_[slot(i, d, v)] > res_.iterations; }

    // Cell (i, d) loses value old: forbid putting it back (value attribute) or touching the cell (cell attribute).
    void forbid(int i, int d, int old, std::int64_t until) { tabu_until_[slot(i, d, old)] = until; }

    bool is_tabu(const Move& m) const {
        const Roster& r = ev_.roster();
        if (m.kind == Move::kChange) return blocked(m.i, m.day, m.shift);
        if (m.kind == Move::kPair) return blocked(m.i, m.day, m.shift) || blocked(m.i, m.day2, m.shift2);
        for (int d = m.day; d < m.day + m.length; ++d) {
            const int a = r.get(m.i, d);
            const int b = r.get(m.j, d);
            if (a != b && (blocked(m.i, d, b) || blocked(m.j, d, a))) return true;
        }
        return false;
    }

    // Called before the move is made, so the old values are still in the roster. With the cell attribute both cells
    // of a pair are marked even if one keeps its value, as in v1.0.
    void make_tabu(const Move& m) {
        const auto until = res_.iterations + rng_.between(tenure_lo_, tenure_hi_);
        const Roster& r = ev_.roster();
        auto mark = [&](int i, int d, int now) {
            const int old = r.get(i, d);
            if (!by_value_ || old != now) forbid(i, d, old, until);
        };
        if (m.kind == Move::kChange) {
            mark(m.i, m.day, m.shift);
            return;
        }
        if (m.kind == Move::kPair) {
            mark(m.i, m.day, m.shift);
            mark(m.i, m.day2, m.shift2);
            return;
        }
        for (int d = m.day; d < m.day + m.length; ++d) {
            const int a = r.get(m.i, d);
            const int b = r.get(m.j, d);
            if (a != b) {
                forbid(m.i, d, a, until);
                forbid(m.j, d, b, until);
            }
        }
    }

    void adapt_penalties() {
        for (int r = 0; r < kNumRules; ++r) {
            const auto k = ux(r);
            const double step = 1.0 + opt_.penalty_step;
            lambda_[k] = ev_.violation()[k] > 0 ? lambda_[k] * step : lambda_[k] / step;
            lambda_[k] =
                std::clamp(lambda_[k], start_weight_[k] * opt_.penalty_floor, start_weight_[k] * opt_.penalty_ceiling);
        }
        refresh_weights();
    }

    void refresh_weights() {
        for (int r = 0; r < kNumRules; ++r) weights_[ux(r)] = std::max<std::int64_t>(1, std::llround(lambda_[ux(r)]));
    }

    void restart() {
        ev_ = Evaluator(inst_, have_best_ ? best_ : best_any_);
        if (opt_.chains && have_best_) polish();
        kick(ev_, rng_, opt_.base.kick_size > 0 ? opt_.base.kick_size : std::max(3, inst_.num_staff() / 10));
        std::fill(tabu_until_.begin(), tabu_until_.end(), 0);
        ++res_.restarts;
    }

    void record_best() {
        best_ = ev_.roster();
        best_cost_ = ev_.cost();
        have_best_ = true;
        res_.seconds_to_best = clock_.seconds();
        res_.history.push_back({res_.seconds_to_best, res_.iterations, best_cost_});
    }

    TabuResult finish() {
        res_.roster = have_best_ ? best_ : best_any_;
        res_.breakdown = evaluate(inst_, res_.roster);
        res_.seconds = clock_.seconds();
        return res_;
    }

    const Instance& inst_;
    const TabuOptions& opt_;
    Rng rng_;
    Clock clock_;
    Evaluator ev_;
    Replanner planner_;
    std::vector<int> picked_;
    std::vector<std::vector<int>> saved_;
    bool by_value_;
    int values_;                            // shift types plus "off"
    std::vector<std::int64_t> tabu_until_;  // iteration until which each slot() stays tabu
    int tenure_lo_ = 0;
    int tenure_hi_ = 0;
    std::array<double, kNumRules> start_weight_{};
    std::array<double, kNumRules> lambda_{};
    Weights weights_{};
    std::vector<int> short_days_;
    std::vector<std::pair<int, int>> short_;  // (day, shift) cells with fewer people than required
    std::vector<std::pair<int, int>> over_;   // and with more
    std::vector<std::pair<int, int>> open_;   // N6: shifts the chain still has to fill
    std::vector<int> focus_;
    std::vector<int> bad_;  // employees who break a rule, while the roster is not legal

    Roster best_;
    std::int64_t best_cost_ = 0;
    bool have_best_ = false;
    Roster best_any_;
    std::int64_t best_any_score_ = 0;
    TabuResult res_;
};

}  // namespace

TabuResult tabu_search(const Instance& inst, const Roster& start, const TabuOptions& opt) {
    return Tabu(inst, start, opt).run();
}

}  // namespace roster

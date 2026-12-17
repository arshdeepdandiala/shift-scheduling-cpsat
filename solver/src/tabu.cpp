#include "roster/tabu.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>

#include "roster/search_util.hpp"

namespace roster {
namespace {

std::size_t ux(int k) {
    return static_cast<std::size_t>(k);
}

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
          tabu_until_(ux(inst.num_staff() * inst.horizon), 0) {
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
            const std::int64_t value = d.weighted(weights_);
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
        ev_.apply(best_move);
        make_tabu(best_move);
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
        if (u < 0.35) {
            const int d = rng_.unit() < 0.5 ? focus : rng_.below(h);
            return Move::change(i, d, rng_.between(-1, inst_.num_shifts() - 1));
        }
        if (u < 0.75 || !opt_.block_moves || h < 2) return Move::swap(i, j, focus);
        const int len = rng_.between(2, std::min(7, h));
        const int first = std::clamp(focus - rng_.below(len), 0, h - len);
        return Move::block_swap(i, j, first, len);
    }

    // Half of the focus days are days with a cover shortfall, when there are any; the rest are random.
    void pick_focus_days() {
        const int h = inst_.horizon;
        const int nt = inst_.num_shifts();
        short_days_.clear();
        for (int d = 0; d < h; ++d)
            for (int t = 0; t < nt; ++t)
                if (ev_.cover_count(d, t) < inst_.cover(d, t).requirement) {
                    short_days_.push_back(d);
                    break;
                }
        focus_.clear();
        for (int k = 0; k < opt_.focus_days; ++k) {
            const bool shortfall = !short_days_.empty() && rng_.unit() < 0.5;
            focus_.push_back(shortfall ? short_days_[ux(rng_.below(static_cast<int>(short_days_.size())))]
                                       : rng_.below(h));
        }
    }

    bool is_tabu(const Move& m) const {
        const auto it = res_.iterations;
        auto cell = [&](int i, int d) { return tabu_until_[ux(i * inst_.horizon + d)] > it; };
        if (m.kind == Move::kChange) return cell(m.i, m.day);
        for (int d = m.day; d < m.day + m.length; ++d)
            if (ev_.roster().get(m.i, d) != ev_.roster().get(m.j, d) && (cell(m.i, d) || cell(m.j, d))) return true;
        return false;
    }

    // Called after the move is made, so changed cells are those where the two employees still differ.
    void make_tabu(const Move& m) {
        const auto until = res_.iterations + rng_.between(tenure_lo_, tenure_hi_);
        auto set = [&](int i, int d) { tabu_until_[ux(i * inst_.horizon + d)] = until; };
        if (m.kind == Move::kChange) {
            set(m.i, m.day);
            return;
        }
        for (int d = m.day; d < m.day + m.length; ++d) {
            if (ev_.roster().get(m.i, d) != ev_.roster().get(m.j, d)) {
                set(m.i, d);
                set(m.j, d);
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
    std::vector<std::int64_t> tabu_until_;
    int tenure_lo_ = 0;
    int tenure_hi_ = 0;
    std::array<double, kNumRules> start_weight_{};
    std::array<double, kNumRules> lambda_{};
    Weights weights_{};
    std::vector<int> short_days_;
    std::vector<int> focus_;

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

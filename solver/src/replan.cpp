#include "roster/replan.hpp"

#include <algorithm>
#include <limits>
#include <numeric>

namespace roster {
namespace {

constexpr std::int64_t kInf = std::numeric_limits<std::int64_t>::max() / 4;
// Most states a day may have; past it, minutes are counted in coarser units.
constexpr std::int64_t kMaxStates = 2'000'000;

std::size_t ux(std::int64_t k) {
    return static_cast<std::size_t>(k);
}

std::int64_t cover_cost(const Cover& c, int n) {
    return static_cast<std::int64_t>(c.weight_under) * std::max(0, c.requirement - n) +
           static_cast<std::int64_t>(c.weight_over) * std::max(0, n - c.requirement);
}

}  // namespace

Replanner::Replanner(const Instance& inst) : inst_(inst) {
    int g = 0;
    for (const auto& s : inst.shifts) g = std::gcd(g, s.minutes);
    unit_ = std::max(1, g);
}

ReplanResult Replanner::best_row(const Evaluator& ev, int i, int price_rounds) {
    const int nt = inst_.num_shifts();
    const int h = inst_.horizon;
    add_cost_.assign(ux(h * nt), 0);
    for (int d = 0; d < h; ++d)
        for (int t = 0; t < nt; ++t) {
            const int others = ev.cover_count(d, t) - (ev.roster().get(i, d) == t ? 1 : 0);
            const Cover& c = inst_.cover(d, t);
            add_cost_[ux(d * nt + t)] = cover_cost(c, others + 1) - cover_cost(c, others);
        }

    const Staff& s = inst_.staff[ux(i)];
    std::vector<std::int64_t> price(ux(nt), 0);
    std::int64_t step = 1;
    for (int d = 0; d < h; ++d)
        for (int t = 0; t < nt; ++t) step = std::max<std::int64_t>(step, inst_.cover(d, t).weight_under);

    ReplanResult best;
    std::int64_t best_cost = kInf;
    for (int round = 0; round <= price_rounds; ++round) {
        ReplanResult r = walk(i, price);
        if (!r.found) break;
        std::vector<int> count(ux(nt), 0);
        for (int v : r.row)
            if (v != kOff) ++count[ux(v)];
        bool within = true;
        for (int t = 0; t < nt; ++t) {
            r.cost -= price[ux(t)] * count[ux(t)];  // report the true cost, without the prices
            if (count[ux(t)] > s.max_shifts[ux(t)]) {
                within = false;
                price[ux(t)] += step * (count[ux(t)] - s.max_shifts[ux(t)]);
            }
        }
        if (within) {
            if (r.cost < best_cost) {
                best = r;
                best_cost = r.cost;
            }
            break;  // prices only rise, so later rounds cannot do better
        }
        step *= 2;
    }
    return best;
}

ReplanResult Replanner::walk(int i, const std::vector<std::int64_t>& price) {
    const Staff& s = inst_.staff[ux(i)];
    const int nt = inst_.num_shifts();
    const int h = inst_.horizon;
    const int nv = nt + 1;  // value 0 is a day off, value t + 1 is shift t

    // State: (last value, run length, run touches day 0, weekends worked, units worked).
    const int run_cap = std::max({1, s.max_consecutive_shifts, s.min_consecutive_shifts, s.min_consecutive_days_off});
    const bool track_weekends = s.max_weekends < inst_.num_weekends();
    const int nw = track_weekends ? s.max_weekends + 1 : 1;
    const std::int64_t per_unit_states = static_cast<std::int64_t>(nv) * (run_cap + 1) * 2 * nw;
    int unit = unit_;
    const int max_units = static_cast<int>(std::min<std::int64_t>(kMaxUnits, kMaxStates / per_unit_states));
    if (s.max_minutes / unit > max_units) unit *= (s.max_minutes / unit + max_units - 1) / max_units;
    units_.assign(ux(nt), 0);
    for (int t = 0; t < nt; ++t)
        units_[ux(t)] = std::max(1, (inst_.shifts[ux(t)].minutes + unit / 2) / unit);  // a shift always counts
    const int top = s.max_minutes / unit;                                              // most units allowed
    const int bottom = (s.min_minutes + unit - 1) / unit;                              // fewest units allowed
    const int nm = top + 1;
    const std::int64_t states = per_unit_states * nm;

    auto index = [&](int last, int run, int edge, int w, int m) {
        return static_cast<std::int32_t>(
            (((static_cast<std::int64_t>(last) * (run_cap + 1) + run) * 2 + edge) * nw + w) * nm + m);
    };

    // Each day keeps its reachable states and, for each, the position of the state it came from in the day before.
    cost_now_.assign(ux(states), kInf);
    cost_next_.assign(ux(states), kInf);
    pos_.assign(ux(states), -1);
    layers_.resize(ux(h + 1));
    for (auto& layer : layers_) layer.clear();
    const std::int32_t start = index(0, 0, 1, 0, 0);
    cost_now_[ux(start)] = 0;
    layers_[0].push_back({start, -1});

    // Request cost of each value on each day.
    std::vector<std::int64_t> request(ux(h * nv), 0);
    for (int d = 0; d < h; ++d)
        for (int v = 0; v < nv; ++v) {
            const int t = v - 1;
            std::int64_t c = 0;
            for (const auto& q : inst_.on_requests(i, d))
                if (t != q.shift) c += q.weight;
            for (const auto& q : inst_.off_requests(i, d))
                if (t == q.shift) c += q.weight;
            request[ux(d * nv + v)] = c;
        }

    for (int d = 0; d < h; ++d) {
        const int wk = inst_.weekend_of(d);
        const bool same_weekend_as_yesterday = d > 0 && wk >= 0 && inst_.weekend_of(d - 1) == wk;
        const auto& now = layers_[ux(d)];
        auto& next = layers_[ux(d + 1)];
        for (std::size_t at = 0; at < now.size(); ++at) {
            const std::int32_t st = now[at].state;
            const std::int64_t base = cost_now_[ux(st)];
            std::int64_t k = st;
            const int m = static_cast<int>(k % nm);
            k /= nm;
            const int w = static_cast<int>(k % nw);
            k /= nw;
            const int edge = static_cast<int>(k % 2);
            k /= 2;
            const int run = static_cast<int>(k % (run_cap + 1));
            const int last = static_cast<int>(k / (run_cap + 1));

            auto relax = [&](std::int32_t to, std::int64_t c) {
                ++work_;
                const std::size_t slot = ux(to);
                if (cost_next_[slot] == kInf) {
                    pos_[slot] = static_cast<std::int32_t>(next.size());
                    next.push_back({to, static_cast<std::int32_t>(at)});
                }
                if (c < cost_next_[slot]) {
                    cost_next_[slot] = c;
                    next[ux(pos_[slot])].back = static_cast<std::int32_t>(at);
                }
            };

            // A day off.
            if (last != 0) {
                if (edge == 1 || run >= s.min_consecutive_shifts)
                    relax(index(0, 1, 0, w, m), base + request[ux(d * nv)]);
            } else {
                relax(index(0, std::min(run + 1, run_cap), edge, w, m), base + request[ux(d * nv)]);
            }
            // A shift.
            if (s.day_off[ux(d)]) continue;
            for (int t = 0; t < nt; ++t) {
                if (s.max_shifts[ux(t)] == 0) continue;
                const int m2 = m + units_[ux(t)];
                if (m2 > top) continue;
                int run2 = 1;
                int edge2 = d == 0 ? 1 : 0;
                if (last == 0) {
                    if (edge == 0 && run < s.min_consecutive_days_off) continue;
                } else {
                    if (inst_.shifts[ux(last - 1)].cannot_follow[ux(t)]) continue;
                    run2 = run + 1;
                    edge2 = edge;
                    if (run2 > s.max_consecutive_shifts) continue;
                }
                int w2 = w;
                if (track_weekends && wk >= 0 && !(same_weekend_as_yesterday && last != 0)) {
                    if (++w2 > s.max_weekends) continue;
                }
                relax(index(t + 1, run2, edge2, w2, m2),
                      base + add_cost_[ux(d * nt + t)] + price[ux(t)] + request[ux(d * nv + t + 1)]);
            }
        }
        for (const auto& e : now) cost_now_[ux(e.state)] = kInf;
        cost_now_.swap(cost_next_);
    }

    ReplanResult out;
    const auto& final_layer = layers_[ux(h)];
    std::int32_t end = -1;
    std::int64_t end_cost = kInf;
    for (std::size_t at = 0; at < final_layer.size(); ++at) {
        const std::int32_t st = final_layer[at].state;
        if (st % nm < bottom) continue;
        if (cost_now_[ux(st)] < end_cost) {
            end_cost = cost_now_[ux(st)];
            end = static_cast<std::int32_t>(at);
        }
    }
    for (const auto& e : final_layer) cost_now_[ux(e.state)] = kInf;
    if (end < 0) return out;
    out.found = true;
    out.cost = end_cost;
    out.row.assign(ux(h), kOff);
    const std::int64_t per_last = static_cast<std::int64_t>(nm) * nw * 2 * (run_cap + 1);
    std::int32_t at = end;
    for (int d = h; d >= 1; --d) {
        const auto& e = layers_[ux(d)][ux(at)];
        out.row[ux(d - 1)] = static_cast<int>(e.state / per_last) - 1;
        at = e.back;
    }
    return out;
}

}  // namespace roster

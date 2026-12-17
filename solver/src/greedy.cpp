#include "roster/greedy.hpp"

#include <algorithm>
#include <tuple>
#include <vector>

namespace roster {
namespace {
std::size_t ux(int k) {
    return static_cast<std::size_t>(k);
}
}  // namespace

Roster greedy(const Instance& inst) {
    const int h = inst.horizon;
    const int ni = inst.num_staff();
    const int nt = inst.num_shifts();
    Roster r(inst);
    std::vector<int> minutes(ux(ni), 0);
    std::vector<int> count(ux(ni * nt), 0);
    std::vector<std::vector<bool>> weekend(ux(ni), std::vector<bool>(ux(inst.num_weekends()), false));
    std::vector<int> weekends(ux(ni), 0);

    // Length of the run of work (or of days off) that ends on day d - 1, and whether it starts on day 0.
    auto run_before = [&](int i, int d, bool working) {
        int n = 0;
        int j = d - 1;
        while (j >= 0 && r.works(i, j) == working) {
            ++n;
            --j;
        }
        return std::pair{n, j < 0};
    };
    auto legal = [&](int i, int d, int t) {
        const Staff& s = inst.staff[ux(i)];
        if (r.works(i, d) || s.day_off[ux(d)]) return false;
        if (d > 0 && r.works(i, d - 1) && inst.shifts[ux(r.get(i, d - 1))].cannot_follow[ux(t)]) return false;
        if (count[ux(i * nt + t)] >= s.max_shifts[ux(t)]) return false;
        if (minutes[ux(i)] + inst.shifts[ux(t)].minutes > s.max_minutes) return false;
        if (run_before(i, d, true).first >= s.max_consecutive_shifts) return false;
        const auto [rest, from_start] = run_before(i, d, false);
        if (rest > 0 && rest < s.min_consecutive_days_off && !from_start) return false;
        const int w = inst.weekend_of(d);
        return !(w >= 0 && !weekend[ux(i)][ux(w)] && weekends[ux(i)] >= s.max_weekends);
    };
    auto needs_to_continue = [&](int i, int d) {
        const auto [n, from_start] = run_before(i, d, true);
        return n > 0 && n < inst.staff[ux(i)].min_consecutive_shifts && !from_start;
    };
    auto request_weight = [&](const std::vector<Request>& reqs, int t) {
        int w = 0;
        for (const auto& q : reqs) w += q.shift == t ? q.weight : 0;
        return w;
    };
    auto assign = [&](int i, int d, int t) {
        r.set(i, d, t);
        minutes[ux(i)] += inst.shifts[ux(t)].minutes;
        ++count[ux(i * nt + t)];
        const int w = inst.weekend_of(d);
        if (w >= 0 && !weekend[ux(i)][ux(w)]) {
            weekend[ux(i)][ux(w)] = true;
            ++weekends[ux(i)];
        }
    };

    for (int d = 0; d < h; ++d) {
        std::vector<int> order;
        for (int t = 0; t < nt; ++t)
            if (inst.cover(d, t).requirement > 0) order.push_back(t);
        std::stable_sort(order.begin(), order.end(), [&](int x, int y) {
            const Cover& a = inst.cover(d, x);
            const Cover& b = inst.cover(d, y);
            return std::tie(b.weight_under, b.requirement) < std::tie(a.weight_under, a.requirement);
        });
        for (int t : order) {
            for (int k = 0; k < inst.cover(d, t).requirement; ++k) {
                int best = -1;
                std::tuple<bool, int, int, double, int> best_key{};
                for (int i = 0; i < ni; ++i) {
                    if (!legal(i, d, t)) continue;
                    const Staff& s = inst.staff[ux(i)];
                    const std::tuple<bool, int, int, double, int> key{
                        !needs_to_continue(i, d), request_weight(inst.off_requests(i, d), t),
                        -request_weight(inst.on_requests(i, d), t),
                        static_cast<double>(minutes[ux(i)]) / std::max(s.max_minutes, 1), i};
                    if (best < 0 || key < best_key) {
                        best = i;
                        best_key = key;
                    }
                }
                if (best < 0) break;
                assign(best, d, t);
            }
        }
        // Someone part way through a too-short run keeps working, on the shift where an extra person costs least.
        for (int i = 0; i < ni; ++i) {
            if (r.works(i, d) || !needs_to_continue(i, d)) continue;
            int best = -1;
            for (int t = 0; t < nt; ++t)
                if (legal(i, d, t) && (best < 0 || inst.cover(d, t).weight_over < inst.cover(d, best).weight_over))
                    best = t;
            if (best >= 0) assign(i, d, best);
        }
    }
    return r;
}

}  // namespace roster

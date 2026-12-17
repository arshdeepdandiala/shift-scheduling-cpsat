#include "roster/hill_climb.hpp"

#include <algorithm>
#include <numeric>
#include <vector>

#include "roster/search_util.hpp"

namespace roster {

void kick(Evaluator& ev, Rng& rng, int swaps) {
    const int ni = ev.instance().num_staff();
    const int h = ev.instance().horizon;
    if (ni < 2) return;
    for (int k = 0; k < swaps; ++k) {
        const int length = std::min(rng.between(2, 7), h);
        const int i = rng.below(ni);
        int j = rng.below(ni - 1);
        if (j >= i) ++j;
        const Move m = Move::block_swap(i, j, rng.below(h - length + 1), length);
        if (!ev.is_null(m)) ev.apply(m);
    }
}

SearchResult hill_climb(const Instance& inst, const Roster& start, const SearchOptions& opt) {
    const Clock clock;
    Rng rng(opt.seed);
    Evaluator ev(inst, start);
    const int ni = inst.num_staff();
    const int nt = inst.num_shifts();
    const int h = inst.horizon;
    const int kick_size = opt.kick_size > 0 ? opt.kick_size : std::max(3, ni / 10);

    SearchResult res;
    Roster best = ev.roster();
    bool best_legal = ev.legal();
    std::int64_t best_cost = ev.cost();
    std::int64_t best_weighted = ev.weighted(opt.weights);

    // Scan order: days and employees shuffled once per scan.
    std::vector<int> days(static_cast<std::size_t>(h));
    std::vector<int> staff(static_cast<std::size_t>(ni));
    std::iota(days.begin(), days.end(), 0);
    std::iota(staff.begin(), staff.end(), 0);

    auto out_of_time = [&] {
        if (opt.max_moves >= 0 && res.moves >= opt.max_moves) return true;
        return (res.evaluations & 1023) == 0 && clock.seconds() >= opt.time_limit;
    };
    bool stop = false;
    auto try_move = [&](const Move& m) {
        if (ev.is_null(m)) return false;
        ++res.evaluations;
        if (out_of_time()) {
            stop = true;
            return false;
        }
        if (ev.delta(m).weighted(opt.weights) >= 0) return false;
        ev.apply(m);
        ++res.moves;
        return true;
    };

    while (!stop) {
        bool improved = true;
        while (improved && !stop) {
            improved = false;
            std::shuffle(days.begin(), days.end(), rng.engine());
            std::shuffle(staff.begin(), staff.end(), rng.engine());
            for (int d : days) {
                for (int a = 0; a < ni && !stop; ++a) {
                    const int i = staff[static_cast<std::size_t>(a)];
                    for (int t = -1; t < nt && !stop; ++t) improved = try_move(Move::change(i, d, t)) || improved;
                    for (int b = a + 1; b < ni && !stop; ++b)
                        improved = try_move(Move::swap(i, staff[static_cast<std::size_t>(b)], d)) || improved;
                }
                if (stop) break;
            }
        }
        // Local optimum (or out of time): keep it if it is the best so far.
        if (better(ev.legal(), ev.cost(), ev.weighted(opt.weights), best_legal, best_cost, best_weighted)) {
            best = ev.roster();
            best_legal = ev.legal();
            best_cost = ev.cost();
            best_weighted = ev.weighted(opt.weights);
        }
        if (stop) break;
        ev = Evaluator(inst, best);
        kick(ev, rng, kick_size);
        ++res.restarts;
    }

    res.roster = best;
    res.breakdown = evaluate(inst, best);
    res.seconds = clock.seconds();
    return res;
}

}  // namespace roster
